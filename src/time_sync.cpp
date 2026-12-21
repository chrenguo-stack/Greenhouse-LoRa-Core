#include "greenhouse_lora/time_sync.hpp"
#include "aead.hpp"
#include "utf8.hpp"
#include <openssl/crypto.h>
#include <limits>
#include <stdexcept>

namespace greenhouse_lora::experiment {
namespace {
constexpr std::size_t fixed_prefix = 51; // "TS\x01"(3) + 4*4(16) + 2*8(16) + 4+8+2(14) + 2*1(2)
constexpr std::size_t min_packet_size = fixed_prefix + 2 + time_sync_tag_size;

bool valid_name(std::string_view text) {
    return !text.empty() && text.size() <= 32 && v1::detail::utf8(text);
}

void put_be(std::string& out, std::uint64_t value, unsigned width) {
    for (unsigned i = width; i-- > 0;)
        out.push_back(static_cast<char>((value >> (8u * i)) & 0xffu));
}

std::uint64_t get_be(std::string_view in, std::size_t offset, unsigned width) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < width; ++i)
        value = (value << 8u) | static_cast<unsigned char>(in[offset + i]);
    return value;
}

std::optional<std::uint64_t> checked_add(std::uint64_t a, std::uint64_t b) noexcept {
    if (a > std::numeric_limits<std::uint64_t>::max() - b) return {};
    return a + b;
}

std::optional<std::uint64_t> compute_drift(std::uint64_t elapsed_s, std::uint32_t ppm) noexcept {
    if (elapsed_s == 0 || ppm == 0) return 0;
    constexpr std::uint64_t scale = 1'000'000;
    if (elapsed_s > (std::numeric_limits<std::uint64_t>::max() - (scale - 1)) / ppm) return {};
    return (elapsed_s * ppm + (scale - 1)) / scale;
}
} // namespace

std::optional<std::string> issue_time_sync(const Config& config, const Notice& path,
                                           std::uint32_t sync_seq, Time t1_time) {
    if (!valid_name(config.node.value) || config.requests.session == Session{0} ||
        !path.gateway || !valid_name(path.gateway->value) ||
        path.node.value != config.node.value || path.boot == BootId{0} ||
        path.version == PathVersion{0} || sync_seq == 0 ||
        t1_time.error > std::numeric_limits<std::uint16_t>::max() ||
        t1_time.estimate < t1_time.error) {
        return {};
    }
    std::string body;
    body.reserve(fixed_prefix + config.node.value.size() + path.gateway->value.size() +
                 time_sync_tag_size);
    body.append("TS\x01", 3);
    put_be(body, config.domain, 4);
    put_be(body, config.controller, 4);
    put_be(body, config.generation, 4);
    put_be(body, std::uint32_t(config.requests.session), 4);
    put_be(body, std::uint64_t(path.boot), 8);
    put_be(body, std::uint64_t(path.version), 8);
    put_be(body, sync_seq, 4);
    put_be(body, t1_time.estimate, 8);
    put_be(body, t1_time.error, 2);
    put_be(body, config.node.value.size(), 1);
    body += config.node.value;
    put_be(body, path.gateway->value.size(), 1);
    body += path.gateway->value;

    auto tag = crypto::mac(config.root, std::string("N3L-TS1") + body);
    if (!tag) return {};
    body.append(reinterpret_cast<const char*>(tag->data()), time_sync_tag_size);
    return body;
}

NodeClock::NodeClock(Config config, TimeSyncPolicy policy)
    : config_(std::move(config)), policy_(policy) {
    if (!valid_name(config_.node.value) || config_.requests.session == Session{0} ||
        policy_.max_age_s == 0) {
        throw std::invalid_argument("invalid node clock configuration");
    }
}

TimeSyncResult NodeClock::apply(const Router& router, const GatewayId& trusted_source,
                                std::string_view packet, std::uint64_t local_mono_s) {
    if (packet.size() < min_packet_size) return TimeSyncResult::length;
    if (packet[0] != 'T' || packet[1] != 'S' || packet[2] != '\x01')
        return TimeSyncResult::version;

    const std::size_t node_len = static_cast<unsigned char>(packet[49]);
    if (node_len == 0 || node_len > 32 || 50 + node_len >= packet.size())
        return TimeSyncResult::length;
    const std::size_t gw_len = static_cast<unsigned char>(packet[50 + node_len]);
    if (gw_len == 0 || gw_len > 32 || packet.size() != fixed_prefix + node_len + gw_len + time_sync_tag_size)
        return TimeSyncResult::length;

    const std::string_view body = packet.substr(0, packet.size() - time_sync_tag_size);
    const std::string_view wire_tag = packet.substr(packet.size() - time_sync_tag_size);
    auto expected = crypto::mac(config_.root, std::string("N3L-TS1").append(body));
    if (!expected || CRYPTO_memcmp(wire_tag.data(), expected->data(), time_sync_tag_size) != 0)
        return TimeSyncResult::auth;

    const auto domain = static_cast<std::uint32_t>(get_be(body, 3, 4));
    const auto controller = static_cast<std::uint32_t>(get_be(body, 7, 4));
    const auto generation = static_cast<std::uint32_t>(get_be(body, 11, 4));
    const auto session = Session{static_cast<std::uint32_t>(get_be(body, 15, 4))};
    const auto boot = BootId{get_be(body, 19, 8)};
    const auto version = PathVersion{get_be(body, 27, 8)};
    const auto sync_seq = static_cast<std::uint32_t>(get_be(body, 35, 4));
    const auto unix_time = get_be(body, 39, 8);
    const auto error_bound = static_cast<std::uint16_t>(get_be(body, 47, 2));
    const std::string_view wire_node = body.substr(50, node_len);
    const std::string_view wire_gw = body.substr(51 + node_len, gw_len);

    if (domain != config_.domain || controller != config_.controller ||
        generation != config_.generation || session != config_.requests.session ||
        wire_node != config_.node.value) {
        return TimeSyncResult::auth;
    }

    const auto& path = router.state();
    if (!router.now() || !path.gateway || !valid_name(path.gateway->value) ||
        path.node.value != config_.node.value ||
        router.admit(trusted_source, path) != Admission::allow ||
        boot != path.boot || version != path.version || wire_gw != path.gateway->value) {
        return TimeSyncResult::path;
    }

    if (sync_seq == 0 || error_bound > policy_.max_initial_error_s || unix_time < error_bound)
        return TimeSyncResult::invalid;

    if (last_sync_seq_ && sync_seq <= *last_sync_seq_) return TimeSyncResult::replay;

    if (anchor_) {
        if (local_mono_s < anchor_->mono_s) return TimeSyncResult::clock_backward;
        if (anchor_->boot != path.boot) return TimeSyncResult::path;
        if (auto current = now(local_mono_s)) {
            auto new_high = checked_add(unix_time, error_bound);
            if (!new_high || *new_high < current->estimate - current->error)
                return TimeSyncResult::rollback;
        }
    }

    anchor_ = Anchor{unix_time, error_bound, local_mono_s, path.boot};
    last_sync_seq_ = sync_seq;
    return TimeSyncResult::ok;
}

std::optional<Time> NodeClock::now(std::uint64_t local_mono_s) const noexcept {
    if (!anchor_ || local_mono_s < anchor_->mono_s) return {};
    const std::uint64_t elapsed = local_mono_s - anchor_->mono_s;
    if (elapsed > policy_.max_age_s) return {};
    auto drift = compute_drift(elapsed, policy_.drift_ppm);
    if (!drift) return {};
    auto est = checked_add(anchor_->unix_s, elapsed);
    auto err = checked_add(anchor_->error_s, *drift);
    if (!est || !err || *est < *err) return {};
    return Time{*est, *err};
}
} // namespace greenhouse_lora::experiment
