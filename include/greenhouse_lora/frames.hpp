#pragma once

#include "types.hpp"
#include <optional>
#include <string_view>

namespace greenhouse_lora::v1 {
inline constexpr std::size_t min_length = 39, max_length = 128;
enum class Kind : std::uint8_t { request = 1, receipt = 2 };
enum class Result {
    ok, length, magic, version, kind, crc, session, attempt, validity,
    request_time, receipt_time, node_length, payload, utf8,
    wrong_node, stale_path, duplicate, conflict, too_old
};

struct Frame {
    Session session{};
    Sequence sequence{};
    Attempt attempt{};
    Command command;
    std::optional<WireTime> executed_at;

    Kind kind() const noexcept { return executed_at ? Kind::receipt : Kind::request; }
};

// Binary strings may contain zero bytes. Outputs change only on success.
[[nodiscard]] Result encode(const Frame& frame, std::string& out);
[[nodiscard]] Result decode(std::string_view raw, Frame& out);
} // namespace greenhouse_lora::v1
