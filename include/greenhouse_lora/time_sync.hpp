#pragma once

#include "dispatch.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace greenhouse_lora::experiment {
enum class TimeSyncResult {
    ok,
    length,
    version,
    auth,
    path,
    invalid,
    replay,
    clock_backward,
    rollback,
};

struct TimeSyncPolicy {
    std::uint32_t drift_ppm = 50;           // Conservative 40 MHz XTAL drift bound.
    std::uint64_t max_age_s = 21600;        // 6 hours without resync -> fail-closed.
    std::uint16_t max_initial_error_s = 5;  // Max acceptable initial T1+link error bound.
};

inline constexpr std::size_t time_sync_tag_size = 16;

// Trusted T1/controller producer for experimental TS1 authenticated time-sync frames.
[[nodiscard]] std::optional<std::string> issue_time_sync(
    const Config& config, const Notice& path, std::uint32_t sync_seq, Time t1_time);

// In-memory node clock for RTC-less remote control/mixed nodes.
// Resets to unsynchronized on every cold boot / power cycle until valid TS1 sync arrives.
class NodeClock final {
public:
    explicit NodeClock(Config config, TimeSyncPolicy policy = {});
    [[nodiscard]] TimeSyncResult apply(const Router& router, const GatewayId& trusted_source,
                                       std::string_view packet, std::uint64_t local_mono_s);
    [[nodiscard]] std::optional<Time> now(std::uint64_t local_mono_s) const noexcept;
    void invalidate() noexcept { anchor_.reset(); }

private:
    struct Anchor {
        std::uint64_t unix_s;
        std::uint64_t error_s;
        std::uint64_t mono_s;
        BootId boot;
    };
    Config config_;
    TimeSyncPolicy policy_;
    std::optional<Anchor> anchor_;
    std::optional<std::uint32_t> last_sync_seq_;
};
} // namespace greenhouse_lora::experiment
