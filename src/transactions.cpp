#include <greenhouse_lora/transactions.hpp>
#include "utf8.hpp"
#include <stdexcept>
#include <utility>

namespace greenhouse_lora {
namespace {
bool valid(const Command& c) {
    return validate(c) == Status::ok && v1::detail::utf8(c.key.node.value) &&
           v1::detail::utf8(c.payload);
}

bool same(const Command& a, const Command& b) {
    return a.key == b.key && a.issued == b.issued && a.expires == b.expires &&
           a.payload == b.payload;
}
} // namespace

MemoryJournal::MemoryJournal(NodeId node, std::size_t capacity)
    : node_(std::move(node)), capacity_(capacity) {
    if (!capacity || node_.value.empty() || node_.value.size() > 32 ||
        !v1::detail::utf8(node_.value)) throw std::invalid_argument("invalid journal");
}

Status MemoryJournal::advance(Tick now) {
    if (now < now_) return Status::invalid_argument;
    now_ = now;
    for (auto it = records_.begin(); it != records_.end();) {
        if (static_cast<Tick>(it->second.command.expires) <= now) it = records_.erase(it);
        else ++it;
    }
    return Status::ok;
}

Status MemoryJournal::lookup(const CommandKey& key, Record& out) const {
    if (key.node.value != node_.value) return Status::invalid_argument;
    const auto it = records_.find(key.number);
    if (it == records_.end()) return Status::not_found;
    out = it->second;
    return Status::ok;
}

Status MemoryJournal::prepare(const Command& c) {
    if (!valid(c) || !valid_at(c, now_) || c.key.node.value != node_.value)
        return Status::invalid_argument;
    const auto it = records_.find(c.key.number);
    if (it != records_.end())
        return same(it->second.command, c) ? Status::already_exists : Status::conflict;
    if (highest_ && c.key.number <= *highest_) return Status::conflict;
    if (records_.size() == capacity_) return Status::full;
    records_.emplace(c.key.number, Record{c, {}});
    highest_ = c.key.number;
    return Status::ok;
}

Status MemoryJournal::complete(const CommandKey& key, WireTime when) {
    if (key.node.value != node_.value || static_cast<Tick>(when) != now_)
        return Status::invalid_argument;
    const auto it = records_.find(key.number);
    if (it == records_.end()) return Status::not_found;
    if (it->second.executed_at) return Status::already_exists;
    it->second.executed_at = when;
    return Status::ok;
}

Executor::Executor(MemoryJournal& store, Effect effect)
    : store_(store), effect_(std::move(effect)) {
    if (!effect_) throw std::invalid_argument("missing effect");
}

Decision Executor::query(const Command& c, Tick now) {
    if (c.key.node.value != store_.node_.value || !valid(c) || store_.advance(now) != Status::ok)
        return {"invalid"};
    if (!valid_at(c, now)) return {"expired_request"};
    Record saved;
    const auto status = store_.lookup(c.key, saved);
    if (status == Status::not_found) {
        if (store_.highest_ && c.key.number <= *store_.highest_) return {"stale"};
        return {"absent"};
    }
    if (status != Status::ok) return {"storage_error"};
    if (!same(c, saved.command)) return {"conflict"};
    if (!saved.executed_at) return {"unknown"};
    return {"cached", saved.executed_at};
}

Decision Executor::accept(const Command& c, Tick now, Cut cut) {
    auto existing = query(c, now);
    if (existing.action != "absent") return existing;
    if (store_.records_.size() == store_.capacity_) return {"full"};
    if (cut == Cut::before_prepare_commit) return {"interrupted"};
    if (store_.prepare(c) != Status::ok) return {"storage_error"};
    if (cut == Cut::before_effect) return {"interrupted"};
    effect_(c);
    if (cut == Cut::after_effect) return {"interrupted"};
    const auto when = static_cast<WireTime>(now); // Bounded by the v1 expiry.
    if (cut == Cut::before_result_commit) return {"interrupted"};
    if (store_.complete(c.key, when) != Status::ok) return {"unknown"};
    if (cut == Cut::after_result_commit) return {"interrupted"};
    return {"execute", when};
}

Decision Executor::receive(const Router& router, v1::ReceiveWindow& window,
                           const GatewayId& source, const Notice& seen, std::string_view raw,
                           Cut cut) {
    if (window.direction() != v1::Kind::request) return {"rejected", {}, v1::Result::kind};
    if (store_.node_.value != window.node().value) return {"rejected", {}, v1::Result::wrong_node};
    v1::Frame f;
    const auto result = router.receive(window, source, seen, raw, f);
    if (result != v1::Result::ok) return {"rejected", {}, result};
    return accept(f.command, router.now().value(), cut);
}

Transaction::Transaction(Command command, std::uint32_t timeout, Retry retry)
    : command_(std::move(command)), timeout_(timeout), retry_(retry) {
    if (!valid(command_) || !timeout || retry.max_retries == UINT16_MAX)
        throw std::invalid_argument("invalid transaction");
    due_ = static_cast<Tick>(command_.issued);
}

bool Transaction::active(Tick now) {
    if (outcome_ != Outcome::pending || (last_ && now < *last_)) return false;
    last_ = now;
    if (now >= static_cast<Tick>(command_.expires))
        outcome_ = sent_ ? Outcome::unknown : Outcome::expired;
    return outcome_ == Outcome::pending;
}

std::optional<v1::Frame> Transaction::poll(Tick now, const Notice& path,
                                            Session session, Sequence sequence) {
    if (path.node.value != command_.key.node.value || session == Session{0})
        throw std::invalid_argument("invalid send context");
    if (!active(now)) return {};
    if (deadline_) {
        if (now < *deadline_) return {};
        sent_path_.reset();
        if (round_ > retry_.max_retries) {
            outcome_ = sent_ ? Outcome::unknown : Outcome::not_sent;
            return {};
        }
        const auto delay = retry_.backoff(command_.key.node, std::uint32_t(command_.key.number), round_);
        due_ = Tick{std::uint64_t(*deadline_) + delay};
        deadline_.reset();
    }
    if (now < due_) return {};
    ++round_;
    // v1 times, timeout and jitter are 32-bit, all arithmetic here is 64-bit.
    deadline_ = Tick{std::uint64_t(now) + timeout_};
    if (!path.gateway) return {};
    sent_path_ = path;
    sent_ = true;
    return v1::Frame{session, sequence, Attempt{round_}, command_, {}};
}

bool Transaction::ack(const Router& router, v1::ReceiveWindow& window,
                      const GatewayId& source, const Notice& seen, std::string_view raw) {
    if (window.direction() != v1::Kind::receipt || window.node().value != command_.key.node.value ||
        !router.now() || !active(*router.now())) return false;
    v1::Frame f;
    if (router.receive(window, source, seen, raw, f) != v1::Result::ok) return false;
    return confirm(router, source, f);
}

bool Transaction::confirm(const Router& router, const GatewayId& source, const v1::Frame& f) {
    if (!sent_path_ || !deadline_ || *router.now() > *deadline_ ||
        router.admit(source, *sent_path_) != Admission::allow ||
        f.attempt != Attempt{round_} || !same(command_, f.command) ||
        !f.executed_at || static_cast<Tick>(*f.executed_at) > *router.now()) return false;
    outcome_ = Outcome::confirmed;
    executed_ = f.executed_at;
    return true;
}
} // namespace greenhouse_lora
