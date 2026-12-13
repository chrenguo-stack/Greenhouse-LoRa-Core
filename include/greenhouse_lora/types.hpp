#pragma once

#include "status.hpp"
#include <cstdint>
#include <string>

namespace greenhouse_lora {
struct NodeId { std::string value; };
struct GatewayId { std::string value; };

// Distinct domains, even where v1 uses the same field width.
enum class CommandId : std::uint32_t {};
enum class Session : std::uint32_t {};
enum class Sequence : std::uint32_t {};
enum class Attempt : std::uint16_t {};
enum class WireTime : std::uint32_t {};
enum class Tick : std::uint64_t {};
enum class BootId : std::uint64_t {};
enum class PathVersion : std::uint64_t {};

struct CommandKey {
    NodeId node;
    CommandId number{};
};

inline bool operator==(const CommandKey& a, const CommandKey& b) noexcept {
    return a.number == b.number && a.node.value == b.node.value;
}

struct Command {
    CommandKey key;
    std::string payload;
    WireTime issued{};
    WireTime expires{};
};

// Structural bounds only. The codec must verify UTF-8 separately.
[[nodiscard]] Status validate(const Command& command) noexcept;
// Time interval only, assuming a common epoch and step size.
[[nodiscard]] bool valid_at(const Command& command, Tick now) noexcept;
} // namespace greenhouse_lora
