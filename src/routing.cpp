#include <greenhouse_lora/routing.hpp>
#include <greenhouse_lora/clock.hpp>
#include "utf8.hpp"

#include <openssl/sha.h>
#include <algorithm>
#include <array>
#include <limits>
#include <set>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace greenhouse_lora {
namespace {
bool valid_name(const std::string& s) {
    return !s.empty() && v1::detail::utf8(s);
}

bool valid_node(const NodeId& id) {
    return id.value.size() <= 32 && valid_name(id.value);
}

bool same(const std::optional<GatewayId>& a, const std::optional<GatewayId>& b) {
    return a && b ? a->value == b->value : !a && !b;
}

auto revision(const Notice& n) {
    return std::make_pair(n.boot, n.version);
}

auto rank(const NodeId& node, const GatewayId& gateway) {
    // SIM-01 prefixes the UTF-8 byte count as a big-endian uint32.
    std::string bytes(3, '\0');
    bytes.push_back(static_cast<char>(node.value.size()));
    bytes += node.value;
    bytes += gateway.value;
    std::array<unsigned char, SHA256_DIGEST_LENGTH> digest{};
    if (!SHA256(reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size(), digest.data()))
        throw std::runtime_error("SHA-256 unavailable");
    return digest;
}
} // namespace

GatewayView::GatewayView(NodeId node) : node_(std::move(node)) {
    if (!valid_node(node_)) throw std::invalid_argument("invalid view node");
}

Status GatewayView::update(const Notice& n) {
    if (n.node.value != node_.value || n.boot == BootId{0} ||
        (n.gateway && !valid_name(n.gateway->value))) return Status::invalid_argument;
    if (state_ && revision(n) <= revision(*state_)) {
        if (revision(n) == revision(*state_) && !same(n.gateway, state_->gateway))
            return Status::conflict;
        return Status::already_exists;
    }
    state_ = n;
    return Status::ok;
}

Router::Router(NodeId node, BootId boot, Tick started, RoutingConfig config)
    : config_(config), state_{std::move(node), boot, PathVersion{0}, {}}, started_(started) {
    if (!valid_node(state_.node) || boot == BootId{0} || !config.window || !config.ttl ||
        !config.failures || !config.capacity ||
        checked_add(started, config.window, close_) != Status::ok)
        throw std::invalid_argument("invalid router configuration");
}

Status Router::restart(BootId boot, Tick started) {
    if (boot <= state_.boot || started < now_.value_or(started_)) return Status::invalid_argument;
    Tick close;
    if (checked_add(started, config_.window, close) != Status::ok) return Status::overflow;
    state_ = Notice{state_.node, boot, PathVersion{0}, {}};
    started_ = started;
    close_ = close;
    now_.reset();
    links_.clear();
    return Status::ok;
}

Status Router::observe(Tick time, const Probe& p) {
    if (!valid_name(p.gateway.value)) return Status::invalid_argument;
    if (links_.size() == config_.capacity && !links_.count(p.gateway.value)) return Status::full;
    auto& link = links_[p.gateway.value];
    if (link.last_round && p.round <= *link.last_round) return Status::ok;
    link.last_round = p.round;
    if (!p.signal) {
        if (link.misses < config_.failures) ++link.misses;
        if (link.misses == config_.failures) link.expires.reset();
    } else {
        Tick expires;
        if (checked_add(time, config_.ttl, expires) != Status::ok) return Status::overflow;
        link.signal = *p.signal;
        link.expires = expires;
        link.misses = 0;
    }
    return Status::ok;
}

std::optional<GatewayId> Router::select(const std::vector<GatewayId>& eligible) const {
    if (eligible.empty()) return {};
    auto strongest = std::numeric_limits<std::int32_t>::min();
    for (const auto& id : eligible) {
        if (state_.gateway && state_.gateway->value == id.value) return id;
        strongest = std::max(strongest, links_.at(id.value).signal);
    }
    const auto cutoff = std::int64_t(strongest) - config_.tolerance_db;
    std::optional<GatewayId> best;
    std::array<unsigned char, SHA256_DIGEST_LENGTH> lowest{};
    // Input is sorted by gateway name, so equal digests keep the first name.
    for (const auto& id : eligible) {
        if (links_.at(id.value).signal < cutoff) continue;
        const auto digest = rank(state_.node, id);
        if (!best || digest < lowest) {
            best = id;
            lowest = digest;
        }
    }
    return best;
}

Status Router::snapshot(Tick time, std::vector<RouteSnapshot>& rows) {
    std::vector<GatewayId> eligible;
    for (auto& [name, link] : links_) {
        if (link.expires && *link.expires <= time) link.expires.reset();
        if (link.expires) eligible.push_back(GatewayId{name});
    }
    std::string_view reason = "discovering";
    if (time >= close_) {
        auto next = select(eligible);
        if (same(next, state_.gateway)) {
            reason = next ? "hold" : "empty";
        } else {
            if (state_.version == PathVersion{UINT64_MAX}) return Status::overflow;
            reason = !next ? "lost" : state_.gateway ? "failover" : "selected";
            state_.version = PathVersion{std::uint64_t(state_.version) + 1};
            state_.gateway = std::move(next);
        }
    }
    rows.push_back({time, state_, reason, std::move(eligible)});
    return Status::ok;
}

RouteBatch Router::advance(Tick now, BootId boot, std::vector<Probe> probes) {
    if (boot != state_.boot || now < started_ || (now_ && now <= *now_))
        return {Status::invalid_argument, {}};
    Router staged(*this);
    std::vector<RouteSnapshot> rows;
    std::set<Tick> timers;
    for (const auto& item : links_) {
        const auto expiry = item.second.expires;
        if (expiry && *expiry < now) timers.insert(*expiry);
    }
    const bool closing = (!now_ || *now_ < close_) && close_ <= now;
    if (closing) timers.insert(close_);
    for (Tick t : timers) {
        if (auto s = staged.snapshot(t, rows); s != Status::ok) return {s, {}};
    }
    std::sort(probes.begin(), probes.end(), [](const Probe& a, const Probe& b) {
        const auto x = std::tie(a.gateway.value, a.round);
        const auto y = std::tie(b.gateway.value, b.round);
        return x == y ? a.signal > b.signal : x < y;
    });
    for (const auto& p : probes) {
        if (auto s = staged.observe(now, p); s != Status::ok) return {s, {}};
    }
    // Discovery closes before same-tick probes. Other deadlines allow refresh.
    if (!(closing && now == close_ && probes.empty())) {
        if (auto s = staged.snapshot(now, rows); s != Status::ok) return {s, {}};
    }
    staged.now_ = now;
    *this = std::move(staged);
    return {Status::ok, std::move(rows)};
}

Admission Router::admit(const GatewayId& source, const Notice& seen) const {
    if (!state_.gateway) return Admission::no_path;
    if (source.value != state_.gateway->value || seen.node.value != state_.node.value ||
        revision(seen) != revision(state_) || !same(seen.gateway, state_.gateway))
        return Admission::stale_path;
    return Admission::allow;
}

v1::Result Router::receive(v1::ReceiveWindow& window, const GatewayId& source,
                            const Notice& seen, std::string_view raw, v1::Frame& out) const {
    const bool allowed = window.node().value == state_.node.value &&
                         admit(source, seen) == Admission::allow;
    return window.receive(raw, allowed ? v1::Path::current : v1::Path::rejected, out);
}
} // namespace greenhouse_lora
