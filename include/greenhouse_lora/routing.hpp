#pragma once

#include "window.hpp"
#include <map>
#include <optional>
#include <string_view>
#include <vector>

namespace greenhouse_lora {
struct RoutingConfig {
    std::uint64_t window = 5, ttl = 12, failures = 2;
    std::uint32_t tolerance_db = 3;
    std::size_t capacity = 32;
};

struct Probe {
    GatewayId gateway;
    std::uint64_t round;
    std::optional<std::int32_t> signal; // Absent means scheduled timeout.
};

struct Notice {
    NodeId node;
    BootId boot;
    PathVersion version;
    std::optional<GatewayId> gateway;
};

struct RouteSnapshot {
    Tick time;
    Notice path;
    std::string_view reason; // Static literal.
    std::vector<GatewayId> eligible;
};

struct RouteBatch {
    Status status;
    std::vector<RouteSnapshot> rows;
};

enum class Admission { allow, no_path, stale_path };

class GatewayView {
public:
    explicit GatewayView(NodeId node);
    // Older or identical notices return already_exists.
    [[nodiscard]] Status update(const Notice& notice);
    const std::optional<Notice>& state() const noexcept { return state_; }
private:
    NodeId node_;
    std::optional<Notice> state_;
};

class Router {
public:
    Router(NodeId node, BootId boot, Tick started, RoutingConfig config = {});
    [[nodiscard]] Status restart(BootId boot, Tick started);
    [[nodiscard]] RouteBatch advance(Tick now, BootId boot, std::vector<Probe> probes = {});
    std::optional<Tick> now() const noexcept { return now_; }
    // Only the final notice is authoritative. Copy it to retain a historical grant.
    const Notice& state() const noexcept { return state_; }
    [[nodiscard]] Admission admit(const GatewayId& source, const Notice& seen) const;
    [[nodiscard]] v1::Result receive(v1::ReceiveWindow& window, const GatewayId& source,
                                     const Notice& seen, std::string_view raw, v1::Frame& out) const;

private:
    // Stage a whole step before committing any timer or probe changes.
    Router(const Router&) = default;
    Router& operator=(Router&&) = default;
    struct Link {
        std::optional<std::uint64_t> last_round;
        std::uint64_t misses = 0;
        std::int32_t signal = 0;
        std::optional<Tick> expires;
    };
    RoutingConfig config_;
    Notice state_;
    Tick started_, close_{};
    std::optional<Tick> now_;
    std::map<std::string, Link> links_;

    Status observe(Tick time, const Probe& probe);
    Status snapshot(Tick time, std::vector<RouteSnapshot>& rows);
    std::optional<GatewayId> select(const std::vector<GatewayId>& eligible) const;
};
} // namespace greenhouse_lora
