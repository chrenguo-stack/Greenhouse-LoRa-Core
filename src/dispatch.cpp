#include <greenhouse_lora/dispatch.hpp>
#include "aead.hpp"
#include <openssl/crypto.h>
#include <memory>
#include <stdexcept>
#include <utility>

namespace greenhouse_lora::experiment {
namespace {
constexpr int header_size = 6, tag_size = 16, overhead = header_size + tag_size;

void append(std::string& s, std::uint64_t value, unsigned width = 4) {
    while (width) s.push_back(static_cast<char>(value >> (8 * --width)));
}

// Q-V1.1 split profile uses one wire time unit per second.
bool bounded(const Command& c) {
    return c.issued < c.expires && std::uint32_t(c.expires) - std::uint32_t(c.issued) <= 10;
}

bool usable(const Config& config, const Notice& path) {
    return path.node.value == config.node.value && path.gateway &&
           !path.gateway->value.empty() && path.gateway->value.size() <= 32;
}

// Inputs are bounded by the codec and fixed provisioning limits. Decrypted
// bytes stay private until GCM finalization has verified the entire tag.
std::optional<std::string> crypt(const Config& config, const Notice& path, v1::Kind kind,
                                 Session session, std::string_view header,
                                 std::string_view input, bool encrypt) {
    std::string context = "N3L-D2";
    append(context, config.domain);
    append(context, config.controller);
    append(context, config.generation);
    context.push_back(static_cast<char>(kind));
    context.push_back(static_cast<char>(config.node.value.size()));
    context += config.node.value;
    append(context, std::uint32_t(session));

    auto key = crypto::mac(config.root, context);
    if (!key) return {};

    std::string nonce(4, '\0');
    append(nonce, std::uint32_t(session));
    nonce += header.substr(2);
    std::string aad = context;
    aad += header;
    append(aad, std::uint64_t(path.boot), 8);
    append(aad, std::uint64_t(path.version), 8);
    aad.push_back(static_cast<char>(path.gateway->value.size()));
    aad += path.gateway->value;

    return crypto::gcm(*key, nonce, aad, input, encrypt);
}
} // namespace

Dispatcher::Dispatcher(Config config, std::size_t capacity, Executor::Effect effect,
                       std::shared_ptr<Recovery> recovery)
    : config_(std::move(config)), capacity_(capacity), journal_(config_.node, capacity),
      recovery_(std::move(recovery)), effect_(std::move(effect)),
      requests_(config_.node, v1::Kind::request),
      receipts_(config_.node, v1::Kind::receipt) {
    if (!effect_) throw std::invalid_argument("missing effect");
    if (recovery_) {
        const auto& scope = recovery_->scope();
        if (scope.node.value != config_.node.value || scope.domain != config_.domain ||
            scope.controller != config_.controller)
            throw std::invalid_argument("recovery scope mismatch");
    }
    if (requests_.register_session(config_.requests.session) != v1::Result::ok ||
        receipts_.register_session(config_.receipts.session) != v1::Result::ok)
        throw std::invalid_argument("missing registered session");
}

std::optional<ForwardKey> issue_forward_key(const GatewayTrust& trust, const Config& c,
                                            const GatewayId& id, v1::Kind kind) {
    const auto& a = trust.gateways[0].value;
    const auto& b = trust.gateways[1].value;
    if (a.empty() || b.empty() || a.size() > 32 || b.size() > 32 || a == b ||
        (id.value != a && id.value != b) || c.node.value.empty() || c.node.value.size() > 32 ||
        trust.root == c.root || (kind != v1::Kind::request && kind != v1::Kind::receipt))
        return {};
    std::string context = "N3L-H1-key";
    append(context, c.domain);
    append(context, c.controller);
    append(context, c.generation);
    context.push_back(static_cast<char>(kind));
    context.push_back(static_cast<char>(c.node.value.size()));
    context += c.node.value;
    context.push_back(static_cast<char>(id.value.size()));
    context += id.value;
    return crypto::mac(trust.root, context);
}

std::optional<std::string> forward_packet(const ForwardKey& key, const Notice& path,
                                          v1::Kind kind, std::string_view d2) {
    if (!path.gateway || path.gateway->value.empty() || path.gateway->value.size() > 32 ||
        path.node.value.empty() || path.node.value.size() > 32 ||
        (kind != v1::Kind::request && kind != v1::Kind::receipt) ||
        d2.size() < v1::min_length + overhead || d2.size() > v1::max_length + overhead ||
        d2.substr(0,2) != "D2") return {};
    std::string input = "N3L-H1-frame";
    input.push_back(static_cast<char>(kind));
    append(input, std::uint64_t(path.boot), 8);
    append(input, std::uint64_t(path.version), 8);
    input.push_back(static_cast<char>(path.node.value.size()));
    input += path.node.value;
    input.push_back(static_cast<char>(path.gateway->value.size()));
    input += path.gateway->value;
    input += d2;
    auto tag = crypto::mac(key, input);
    if (!tag) return {};
    return std::string(d2).append(reinterpret_cast<const char*>(tag->data()), proof_size);
}

Dispatcher::Dispatcher(Config c, std::size_t capacity, Executor::Effect effect,
                       std::shared_ptr<Recovery> recovery, GatewayTrust trust,
                       std::optional<ControlEnd> end)
    : Dispatcher(std::move(c), capacity, std::move(effect), std::move(recovery)) {
    // The existing journal commits the next floor before the first packet.
    if ((end && end != ControlEnd::controller && end != ControlEnd::node) ||
        !recovery_ || config_.requests.session != Session{config_.generation} ||
        config_.receipts.session != Session{config_.generation} ||
        !issue_forward_key(trust, config_, trust.gateways[0], v1::Kind::request) ||
        !recovery_->claim_session(config_.requests.session))
        throw std::invalid_argument("invalid or unavailable gateway grant");
    trust_ = std::move(trust);
    end_ = end;
}

bool Dispatcher::boot_matches(const Notice& path) const noexcept {
    // The trusted router tracks the node boot, not the controller's local boot.
    return end_ == ControlEnd::controller || !recovery_ || recovery_->boot() == path.boot;
}

void Dispatcher::revoke() noexcept {
    revoked_ = true;
    if (end_ != ControlEnd::controller) return;
    for (auto& item : pending_) {
        auto& tx = item.second.tx;
        if (tx.outcome_ == Outcome::pending)
            tx.outcome_ = tx.sent_ ? Outcome::unknown : Outcome::not_sent;
    }
}

bool Dispatcher::revoke_if_current(const Scope& scope, Session session) noexcept {
    if (!end_ || scope.domain != config_.domain || scope.controller != config_.controller ||
        scope.node.value != config_.node.value || session != config_.requests.session ||
        !recovery_->latest_session(session)) return false;
    revoke();
    return true;
}

bool Dispatcher::revoked() const noexcept {
    return revoked_ || (trust_ && !recovery_->latest_session(config_.requests.session));
}

Status Dispatcher::add(const Command& command, std::uint32_t timeout, Retry retry) {
    if (recovery_ && !recovery_->ready()) return Status::storage_error;
    if (end_ == ControlEnd::node || (end_ && !bounded(command)) ||
        revoked() || command.key.node.value != config_.node.value || !timeout ||
        retry.max_retries == UINT16_MAX || validate(command) != Status::ok)
        return Status::invalid_argument;
    auto id = command.key.number;
    if (pending_.count(id)) return Status::already_exists;
    if (highest_ && id <= *highest_) return Status::conflict;
    if (pending_.size() >= capacity_) return Status::full;
    try {
        pending_.try_emplace(id, command, timeout, retry);
    } catch (const std::invalid_argument&) {
        return Status::invalid_argument;
    }
    highest_ = id;
    return Status::ok;
}

bool Dispatcher::remove(CommandId id) { return pending_.erase(id) != 0; }

std::optional<Outcome> Dispatcher::outcome(CommandId id) const {
    auto it = pending_.find(id);
    if (it == pending_.end()) return {};
    return it->second.tx.outcome();
}

bool Dispatcher::rotate(Config replacement) {
    if (trust_ || replacement.node.value != config_.node.value ||
        replacement.domain != config_.domain || replacement.controller != config_.controller ||
        replacement.generation <= config_.generation ||
        replacement.requests.session <= config_.requests.session ||
        replacement.receipts.session <= config_.receipts.session) return false;
    // Both sessions are strictly newer than the registered nonzero values.
    (void)requests_.register_session(replacement.requests.session);
    (void)receipts_.register_session(replacement.receipts.session);
    config_ = std::move(replacement);
    revoked_ = false;
    return true;
}

std::optional<Packet> Dispatcher::poll(CommandId id, const Router& router, Sequence seq) {
    auto it = pending_.find(id);
    if (it == pending_.end() || !router.now() || router.state().node.value != config_.node.value)
        return {};
    auto path = router.state();
    const auto& stream = config_.requests;
    if (revoked() || !stream.next || seq < *stream.next || !usable(config_, path) ||
        ((recovery_ && !recovery_->ready()) || !boot_matches(path)))
        path.gateway.reset();
    auto& entry = it->second;
    auto frame = entry.tx.poll(*router.now(), path, stream.session, seq);
    if (!frame) return {};
    auto packet = seal_frame(*frame, path);
    if (packet && !entry.first_sent) entry.first_sent = router.now();
    return packet;
}

std::optional<Packet> Dispatcher::seal(const v1::Frame& f, const Notice& path) {
    // Split requests must pass through Transaction::poll (including issued and expiry).
    if (end_ && (end_ != ControlEnd::node || f.kind() != v1::Kind::receipt)) return {};
    return seal_frame(f, path);
}

std::optional<Packet> Dispatcher::seal_frame(const v1::Frame& f, const Notice& path) {
    auto& stream = f.kind() == v1::Kind::request ? config_.requests : config_.receipts;
    if ((recovery_ && !recovery_->ready()) || !boot_matches(path)) return {};
    if (revoked() || !usable(config_, path) || f.command.key.node.value != config_.node.value ||
        f.session != stream.session || !stream.next || f.sequence < *stream.next) return {};
    std::string raw;
    if (v1::encode(f, raw) != v1::Result::ok) return {};

    // Reserve before crypto. A failed attempt burns this nonce too.
    auto seq = std::uint32_t(f.sequence);
    if (seq == UINT32_MAX) stream.next.reset();
    else stream.next = Sequence{seq + 1};
    std::string header = "D2";
    append(header, seq);
    auto body = crypt(config_, path, f.kind(), stream.session, header, raw, true);
    if (!body) return {};
    return Packet{header + *body, raw.size() + overhead + (trust_ ? proof_size : 0) > v1::max_length};
}

Decision Dispatcher::receive(const Router& router, const GatewayId& source,
                             v1::Kind expected, std::string_view packet,
                             std::optional<Time> trusted_time) {
    if (trust_) {
        if (!recovery_->ready()) return {"storage_error"};
        if (revoked()) return {"revoked"};
        if ((end_ == ControlEnd::controller && expected != v1::Kind::receipt) ||
            (end_ == ControlEnd::node && expected != v1::Kind::request)) return {"direction"};
        const auto& path = router.state();
        if (!path.gateway || path.gateway->value != source.value || packet.size() < proof_size)
            return {"source"};
        auto key = issue_forward_key(*trust_, config_, source, expected);
        if (!key) return {"source"};
        auto body = packet.substr(0, packet.size() - proof_size);
        auto verified = forward_packet(*key, path, expected, body);
        if (!verified || CRYPTO_memcmp(verified->data() + body.size(),
                                       packet.data() + body.size(), proof_size) != 0)
            return {"source"};
        packet = body;
    }
    if (packet.size() < v1::min_length + overhead || packet.size() > v1::max_length + overhead ||
        packet.substr(0, 2) != "D2" ||
        (expected != v1::Kind::request && expected != v1::Kind::receipt)) return {"format"};
    if (revoked()) return {"revoked"};
    if (recovery_ && !recovery_->ready()) return {"storage_error"};
    const auto& path = router.state();
    if (!router.now() || !usable(config_, path) ||
        !boot_matches(path)) return {"path"};
    const bool request = expected == v1::Kind::request;
    auto session = request ? config_.requests.session : config_.receipts.session;
    auto raw = crypt(config_, path, expected, session, packet.substr(0, header_size),
                     packet.substr(header_size), false);
    if (!raw) return {"auth"};
    if (router.admit(source, path) != Admission::allow) return {"path"};
    // v1 sequence is at offset 10. Never accept a different outer nonce.
    if (std::string_view(*raw).substr(10, 4) != packet.substr(2, 4)) return {"format"};
    v1::Frame f;
    auto& window = request ? requests_ : receipts_;
    auto result = router.receive(window, source, path, *raw, f);
    if (result != v1::Result::ok) return {"rejected", {}, result};
    if (request) {
        if (end_ && !bounded(f.command)) return {"outside"};
        if (recovery_) return recovery_->accept(f.command, trusted_time, effect_);
        return Executor(journal_, std::ref(effect_)).accept(f.command, *router.now());
    }

    auto it = pending_.find(f.command.key.number);
    if (it == pending_.end()) return {"unowned"};
    auto& entry = it->second;
    if (!entry.tx.active(*router.now()) || !entry.first_sent || !f.executed_at ||
        static_cast<Tick>(*f.executed_at) < *entry.first_sent ||
        !entry.tx.confirm(router, source, f)) return {"mismatch"};
    return {"confirmed", entry.tx.executed()};
}
} // namespace greenhouse_lora::experiment
