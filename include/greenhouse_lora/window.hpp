#pragma once

#include "frames.hpp"
#include <array>

namespace greenhouse_lora::v1 {
// Caller supplies the trusted decision for this frame, never taken from v1 bytes.
enum class Path { rejected, current };

class ReceiveWindow {
public:
    ReceiveWindow(NodeId node, Kind direction);
    Kind direction() const noexcept { return direction_; }
    const NodeId& node() const noexcept { return node_; }
    [[nodiscard]] Result register_session(Session session);
    [[nodiscard]] Result receive(std::string_view raw, Path path, Frame& out);

private:
    struct Slot {
        Sequence sequence{};
        std::string bytes;
    };
    NodeId node_;
    Kind direction_;
    Session session_{};
    std::uint32_t highest_ = 0;
    std::array<Slot, 64> slots_{};
};
} // namespace greenhouse_lora::v1
