#include <greenhouse_lora/sample_store.hpp>
#include <greenhouse_lora/dispatch.hpp>
#include "snapshot.hpp"
#include "aead.hpp"
#include "utf8.hpp"
#include <openssl/crypto.h>
#include <algorithm>
#include <iterator>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace greenhouse_lora::sample {
namespace {
constexpr std::size_t header_size = 44, tag_size = 16, batch_size = 19, item_size = 9;
constexpr std::size_t min_packet = header_size + 2 + batch_size + item_size + tag_size;
constexpr std::size_t offer_size = 6 + 32;
constexpr std::uint8_t version = 2, kind = 3;
struct Metric {
    std::int32_t low, high;
    std::int8_t exponent;
    std::uint8_t unit;
};
constexpr Metric dictionary[] = {
    {-5000, 10000, -2, 1}, {0, 10000, -2, 2}, {0, 200000, 0, 3},
    {0, 60000, -3, 4}, {INT32_MIN, INT32_MAX, 0, 5}, {0, 200000, 0, 6}
};

bool valid(const Batch& b) {
    if (b.clock > 1 || b.items.empty() || b.items.size() > std::size(dictionary)) return false;
    unsigned last = 0;
    for (const auto& i : b.items) {
        if (i.metric <= last || i.metric > std::size(dictionary)) return false;
        const auto& m = dictionary[i.metric - 1];
        if (i.unit != m.unit || i.exponent != m.exponent || i.quality > 2 ||
            (i.quality && i.raw != 0) || i.raw < m.low || i.raw > m.high) return false;
        last = i.metric;
    }
    return true;
}

bool name(std::string_view s) {
    return !s.empty() && s.size() <= 32 && v1::detail::utf8(s);
}

void put(std::string& s, std::uint64_t n, unsigned width) {
    while (width) s.push_back(static_cast<char>(n >> (8 * --width)));
}

// All callers check the complete fixed header or exact count-derived length first.
std::uint64_t get(std::string_view s, std::size_t offset, unsigned width) {
    std::uint64_t n = 0;
    for (unsigned char b : s.substr(offset, width)) n = (n << 8) | b;
    return n;
}

std::int64_t signed_value(std::uint64_t value, unsigned bits) {
    auto n = static_cast<std::int64_t>(value);
    return n >= (INT64_C(1) << (bits-1)) ? n - (INT64_C(1) << bits) : n;
}

std::string encode(const Batch& b) {
    std::string s;
    put(s, 1, 1);
    put(s, b.clock, 1);
    put(s, b.id, 8);
    put(s, b.time, 8);
    put(s, b.items.size(), 1);
    for (const auto& i : b.items) {
        put(s, i.metric, 2);
        put(s, static_cast<std::uint32_t>(i.raw), 4);
        put(s, static_cast<std::uint8_t>(i.exponent), 1);
        put(s, i.unit, 1);
        put(s, i.quality, 1);
    }
    return s;
}

std::optional<Batch> decode(std::string_view s) {
    if (s.size() < batch_size || s[0] != 1) return {};
    auto count = get(s, 18, 1);
    if (count > std::size(dictionary) || s.size() != batch_size + count * item_size) return {};
    Batch b{get(s, 2, 8), get(s, 10, 8), std::uint8_t(s[1]), {}};
    for (auto i = batch_size; i < s.size(); i += item_size) {
        b.items.push_back({std::uint16_t(get(s, i, 2)),
            std::int32_t(signed_value(get(s, i+2, 4), 32)),
            std::int8_t(signed_value(get(s, i+6, 1), 8)),
            std::uint8_t(s[i+7]), std::uint8_t(s[i+8])});
    }
    if (!valid(b)) return {};
    return b;
}

std::string header(const Provision& p, const Notice& path, std::uint32_t seq, std::size_t total) {
    std::string h = "NS";
    put(h, version, 1);
    put(h, kind, 1);
    put(h, total, 2);
    put(h, p.domain, 4);
    put(h, p.controller, 4);
    put(h, p.generation, 4);
    put(h, std::uint64_t(path.boot), 8);
    put(h, std::uint64_t(path.version), 8);
    put(h, std::uint32_t(p.session), 4);
    put(h, seq, 4);
    put(h, p.node.value.size(), 1);
    put(h, path.gateway->value.size(), 1);
    return h + p.node.value + path.gateway->value;
}

std::string nonce(Session session, std::uint32_t seq) {
    std::string n(4, '\0');
    put(n, std::uint32_t(session), 4);
    put(n, seq, 4);
    return n;
}

bool compatible(Capabilities c) {
    return c.minimum > 0 && c.minimum <= version && c.maximum >= version &&
           c.dictionary == 1 && c.features == 1 && c.limit >= min_packet && c.limit <= 128;
}
} // namespace

bool operator==(const Item& a, const Item& b) noexcept {
    return std::tie(a.metric, a.raw, a.exponent, a.unit, a.quality) ==
           std::tie(b.metric, b.raw, b.exponent, b.unit, b.quality);
}

bool operator==(const Batch& a, const Batch& b) noexcept {
    return std::tie(a.id, a.time, a.clock, a.items) == std::tie(b.id, b.time, b.clock, b.items);
}

Endpoint::Endpoint(Provision p, Role role, Capabilities caps)
    : provision_(std::move(p)), role_(role), caps_(caps), context_("N3L-S4") {
    if (!name(provision_.node.value) || provision_.session == Session{0} ||
        (role != Role::node && role != Role::receiver))
        throw std::invalid_argument("invalid sample identity");
    put(context_, provision_.domain, 4);
    put(context_, provision_.controller, 4);
    put(context_, provision_.generation, 4);
    put(context_, provision_.node.value.size(), 1);
    context_ += provision_.node.value;
    put(context_, std::uint32_t(provision_.session), 4);
}

Result Endpoint::reject(Result why) noexcept {
    if (rejected_ != UINT64_MAX) ++rejected_;
    return why;
}

std::string Endpoint::offer() const {
    std::string msg;
    for (auto b : {std::uint8_t(role_), caps_.minimum, caps_.maximum, caps_.dictionary,
                   caps_.features, caps_.limit}) msg.push_back(static_cast<char>(b));
    auto tag = crypto::mac(provision_.root, context_ + "H" + msg);
    if (!tag) throw std::runtime_error("sample capability MAC unavailable");
    msg.append(reinterpret_cast<const char*>(tag->data()), tag->size());
    return msg;
}

Result Endpoint::negotiate(std::string_view peer) {
    if (state_ != State::initial || !provision_.first_batch ||
        (role_ == Role::node && !provision_.next)) return reject(Result::stopped);
    if (peer.size() != offer_size) return reject(Result::length);
    const auto expected = role_ == Role::node ? Role::receiver : Role::node;
    auto msg = std::string(peer.substr(0, 6));
    auto tag = crypto::mac(provision_.root, context_ + "H" + msg);
    if (!tag || CRYPTO_memcmp(peer.data()+6, tag->data(), tag->size()) ||
        std::uint8_t(msg[0]) != std::uint8_t(expected)) return reject(Result::auth);
    Capabilities other{std::uint8_t(msg[1]), std::uint8_t(msg[2]), std::uint8_t(msg[3]),
                       std::uint8_t(msg[4]), std::uint8_t(msg[5])};
    if (!compatible(caps_) || !compatible(other)) return reject(Result::incompatible);
    limit_ = std::min(caps_.limit, other.limit);
    auto local = offer().substr(0, 6);
    aad_ = context_ + (role_ == Role::node ? local + msg : msg + local);
    peer_ = peer;
    state_ = State::active;
    return Result::ok;
}

void Endpoint::pause() noexcept { state_ = State::paused; }

Result Endpoint::resume(std::string_view peer) {
    if (state_ != State::paused || peer_.empty()) return reject(Result::stopped);
    if (peer.size() != peer_.size() || CRYPTO_memcmp(peer.data(), peer_.data(), peer.size()))
        return reject(Result::incompatible);
    state_ = State::active;
    return Result::ok;
}

Result Endpoint::check(std::uint64_t id, std::string_view body) const {
    if (id < *provision_.first_batch) return Result::stale;
    const auto it = history_.find(id);
    if (it != history_.end()) return body == it->second ? Result::duplicate : Result::conflict;
    if (!history_.empty() && id < history_.rbegin()->first &&
        history_.rbegin()->first - id >= 64) return Result::stale;
    return Result::ok;
}

void Endpoint::remember(std::uint64_t id, std::string body) {
    history_.emplace(id, std::move(body));
    while (history_.rbegin()->first - history_.begin()->first >= 64)
        history_.erase(history_.begin());
}

bool Endpoint::fresh(std::uint32_t seq) const {
    if (!highest_ || seq > *highest_) return true;
    const auto age = *highest_ - seq;
    return age < 64 && !(seen_ & (UINT64_C(1) << age));
}

void Endpoint::mark(std::uint32_t seq) {
    if (!highest_ || seq > *highest_) {
        if (!highest_ || seq - *highest_ >= 64) seen_ = 0;
        else seen_ <<= seq - *highest_;
        highest_ = seq;
    }
    seen_ |= UINT64_C(1) << (*highest_ - seq);
}

Result Endpoint::seal(const Batch& batch, const Notice& path, std::string& packet) {
    if (role_ != Role::node) return reject(Result::direction);
    if (state_ != State::active) return reject(Result::stopped);
    if (!provision_.next) return reject(Result::exhausted);
    if (!path.gateway || !name(path.gateway->value) || path.node.value != provision_.node.value ||
        path.boot == BootId{0} || path.version == PathVersion{0}) return reject(Result::path);
    if (!valid(batch)) return reject(Result::invalid);
    auto body = encode(batch);
    const auto size = header_size + path.node.value.size() + path.gateway->value.size() +
                      body.size() + tag_size;
    if (size > limit_) return reject(Result::length);
    auto result = check(batch.id, body);
    if (result != Result::ok && result != Result::duplicate) return reject(result);
    const auto seq = std::uint32_t(*provision_.next);
    auto h = header(provision_, path, seq, size);
    if (seq == UINT32_MAX) provision_.next.reset();
    else provision_.next = Sequence{seq+1};
    auto key = crypto::mac(provision_.root, context_ + "K");
    if (!key) return reject(Result::auth);
    auto encrypted = crypto::gcm(*key, nonce(provision_.session, seq), aad_ + h, body, true);
    if (!encrypted) return reject(Result::auth);
    remember(batch.id, std::move(body));
    packet = h + *encrypted;
    return Result::ok;
}

Result Endpoint::receive(const Router& router, const GatewayId& source,
                         std::string_view packet, Batch& out) {
    return receive_impl(router,source,packet,out,false);
}

Result Endpoint::receive_impl(const Router& router, const GatewayId& source,
                              std::string_view packet, Batch& out, bool include_duplicate) {
    if (role_ != Role::receiver) return reject(Result::direction);
    if (state_ != State::active) return reject(Result::stopped);
    if (packet.size() < 4 || packet.substr(0, 2) != "NS" || packet[2] != version ||
        packet[3] != kind) return reject(Result::incompatible);
    if (packet.size() < min_packet || packet.size() > limit_ || get(packet, 4, 2) != packet.size())
        return reject(Result::length);
    const auto n = get(packet, 42, 1), g = get(packet, 43, 1);
    const auto offset = header_size + n + g;
    if (!n || !g || n > 32 || g > 32 || offset + tag_size > packet.size())
        return reject(Result::length);
    auto h = std::string(packet.substr(0, offset));
    auto seq = std::uint32_t(get(packet, 38, 4));
    auto key = crypto::mac(provision_.root, context_ + "K");
    if (!key) return reject(Result::auth);
    auto body = crypto::gcm(*key, nonce(provision_.session, seq), aad_ + h,
                            packet.substr(offset), false);
    if (!body) return reject(Result::auth);
    const auto& path = router.state();
    if (!router.now() || !path.gateway || !name(path.gateway->value) ||
        path.node.value != provision_.node.value || router.admit(source, path) != Admission::allow ||
        h != header(provision_, path, seq, packet.size())) return reject(Result::path);
    if (!fresh(seq)) return reject(Result::replay);
    auto batch = decode(*body);
    if (!batch) return reject(Result::invalid);
    mark(seq);
    auto result = check(batch->id, *body);
    if (include_duplicate && result == Result::duplicate) out = std::move(*batch);
    if (result != Result::ok) return reject(result);
    remember(batch->id, std::move(*body));
    out = std::move(*batch);
    return Result::ok;
}

std::size_t LinkBudget::available() const noexcept {
    if ((slot != 32 && slot != 64 && slot != 128 && slot != 240) || extra >= slot) return 0;
    return slot - extra;
}

std::size_t LinkBudget::samples() const noexcept {
    return std::min<std::size_t>(128,available());
}

bool LinkBudget::forwarded(std::size_t bytes) const noexcept {
    constexpr std::size_t d2_overhead = 22;
    return bytes >= v1::min_length + d2_overhead && bytes <= v1::max_length + d2_overhead &&
           bytes + experiment::proof_size <= available();
}

namespace {
constexpr std::size_t pending_limit = 12, window_span = 64;
void require_store(bool ok) {
    if (!ok) throw std::runtime_error("sample continuity unavailable");
}

std::string identity(const Provision& p, Role role) {
    std::string data = "N3L-S1";
    put(data,std::uint8_t(role),1);
    put(data,p.domain,4);
    put(data,p.controller,4);
    put(data,p.node.value.size(),1);
    data += p.node.value;
    put(data,*p.first_batch,8);
    return data;
}
} // namespace

Store::Store(const std::filesystem::path& dir, experiment::Open mode, Provision p,
             Role role, LinkBudget link)
    : endpoint_(p,role,Capabilities{2,2,1,1,std::uint8_t(link.samples())}), next_(p.first_batch) {
    using experiment::Open;
    require_store((mode == Open::install || mode == Open::resume) && next_ &&
                  (role != Role::node || p.next.has_value()));
    file_ = std::make_unique<detail::Snapshot>(dir,mode == Open::install, 128 + window_span*65);
    if (mode == Open::resume) restore(file_->load());
    // Commit the session before releasing an offer, even if no batch follows.
    require_store(commit());
}

Store::~Store() = default;

bool Store::commit() {
    ready_ = false;
    const auto& p = endpoint_.provision_;
    auto data = identity(p,endpoint_.role_);
    put(data,p.generation,4);
    put(data,std::uint32_t(p.session),4);
    put(data,next_.has_value(),1);
    put(data,next_.value_or(0),8);
    const auto& rows = endpoint_.role_ == Role::node ? pending_ : endpoint_.history_;
    put(data,rows.size(),1);
    for (const auto& row : rows) {
        put(data,row.second.size(),1);
        data += row.second;
    }
    ready_ = file_->save(data,limit_);
    return ready_;
}

void Store::restore(std::string_view input) {
    const auto& p = endpoint_.provision_;
    const auto prefix = identity(p,endpoint_.role_);
    require_store(input.substr(0,prefix.size()) == prefix);
    input.remove_prefix(prefix.size());
    auto read = [&](unsigned width) {
        require_store(input.size() >= width);
        auto n = get(input,0,width);
        input.remove_prefix(width);
        return n;
    };
    require_store(read(4) <= p.generation && read(4) < std::uint32_t(p.session));
    const auto active = read(1);
    const auto floor = read(8);
    require_store(active == 1 ? floor >= *p.first_batch : active == 0 && floor == 0);
    if (active) next_ = floor;
    else next_.reset();
    const bool sender = endpoint_.role_ == Role::node;
    if (!sender) require_store(next_ == p.first_batch);
    auto& rows = sender ? pending_ : endpoint_.history_;
    auto count = read(1);
    require_store(count <= (sender ? pending_limit : window_span));
    while (count--) {
        auto size = read(1);
        require_store(size <= input.size() && size <= batch_size + 5*item_size);
        auto body = input.substr(0,size);
        auto batch = decode(body);
        require_store(batch && batch->id >= *p.first_batch &&
                      (!sender || !next_ || batch->id < *next_));
        require_store(rows.emplace(batch->id,body).second);
        input.remove_prefix(size);
    }
    require_store(input.empty());
    if (!rows.empty()) {
        auto high = sender ? (next_ ? *next_-1 : UINT64_MAX) : rows.rbegin()->first;
        require_store(high - rows.begin()->first < window_span);
    }
}

std::string Store::offer() const {
    require_store(ready_);
    return endpoint_.offer();
}

Result Store::negotiate(std::string_view peer) {
    return ready_ ? endpoint_.negotiate(peer) : Result::storage;
}

Result Store::enqueue(std::uint64_t time, std::uint8_t clock, const std::vector<Item>& items,
                      std::uint64_t& assigned) {
    if (!ready_) return Result::storage;
    if (endpoint_.role_ != Role::node) return Result::direction;
    if (!next_) return Result::exhausted;
    if (items.size() > 5) return Result::length;
    Batch batch{*next_,time,clock,items};
    if (!valid(batch)) return Result::invalid;
    auto body = encode(batch);
    // At least one byte is required for any gateway, even when offline.
    if (header_size + endpoint_.provision_.node.value.size() + 1 + body.size() + tag_size > 128)
        return Result::length;
    if (pending_.size() >= pending_limit ||
        (!pending_.empty() && batch.id - pending_.begin()->first >= window_span))
        return Result::full;
    pending_.emplace(batch.id,std::move(body));
    next_ = experiment::successor(batch.id);
    if (!commit()) return Result::storage;
    assigned = batch.id;
    return Result::ok;
}

std::optional<std::vector<std::uint64_t>> Store::pending_ids() const {
    if (!ready_ || endpoint_.role_ != Role::node) return {};
    std::vector<std::uint64_t> ids;
    ids.reserve(pending_.size());
    for (const auto& row : pending_) ids.push_back(row.first);
    return ids;
}

std::optional<Batch> Store::lookup(std::uint64_t id) const {
    if (!ready_) return {};
    const auto& rows = endpoint_.role_ == Role::node ? pending_ : endpoint_.history_;
    auto found = rows.find(id);
    if (found == rows.end()) return {};
    return decode(found->second);
}

Result Store::seal(std::uint64_t id, const Notice& path, std::string& packet) {
    if (!ready_) return Result::storage;
    if (endpoint_.role_ != Role::node) return Result::direction;
    auto batch = lookup(id);
    return batch ? endpoint_.seal(*batch,path,packet) : Result::stale;
}

std::optional<std::string> Store::proof(const Notice& path, const std::string& body) const {
    // Domain separate receipts from offers and encryption. The negotiated context
    // includes both identities and the session. Retries use the same batch body.
    std::string input = "N3L-SA1" + endpoint_.aad_;
    put(input,std::uint64_t(path.boot),8);
    put(input,std::uint64_t(path.version),8);
    put(input,path.gateway->value.size(),1);
    input += path.gateway->value;
    input += body;
    auto tag = crypto::mac(endpoint_.provision_.root,input);
    if (!tag) return {};
    return std::string("A1").append(reinterpret_cast<const char*>(tag->data()),tag_size);
}

Result Store::confirm(std::uint64_t id, const Router& router, const GatewayId& source,
                      std::string_view receipt) {
    if (!ready_) return Result::storage;
    if (endpoint_.role_ != Role::node) return Result::direction;
    if (endpoint_.state_ != Endpoint::State::active) return Result::stopped;
    if (receipt.size() != 2 + tag_size) return Result::length;
    const auto& path = router.state();
    if (!router.now() || !path.gateway || !name(path.gateway->value) ||
        path.node.value != endpoint_.provision_.node.value ||
        router.admit(source,path) != Admission::allow) return Result::path;
    auto row = pending_.find(id);
    if (row == pending_.end()) return Result::stale;
    auto expected = proof(path,row->second);
    if (!expected || CRYPTO_memcmp(receipt.data(),expected->data(),receipt.size()))
        return Result::auth;
    pending_.erase(row);
    return commit() ? Result::ok : Result::storage;
}

Result Store::receive(const Router& router, const GatewayId& source, std::string_view packet,
                      Batch& out, std::string& receipt) {
    Batch provisional{};
    auto result = ready_ ? endpoint_.receive_impl(router,source,packet,provisional,true)
                         : Result::storage;
    receipt.clear(); // Consume the input first in case the caller reuses its wire buffer.
    if (result != Result::ok && result != Result::duplicate) return result;
    // Stage privately. Never expose an in-memory row as a durable duplicate if
    // proof construction or the snapshot write fails. Reopen from disk instead.
    if (result == Result::ok) ready_ = false;
    auto ack = proof(router.state(),endpoint_.history_.at(provisional.id));
    if (!ack) return Result::auth;
    if (result == Result::ok) {
        if (!commit()) return Result::storage;
        out = std::move(provisional);
    }
    receipt = std::move(*ack);
    return result;
}
} // namespace greenhouse_lora::sample
