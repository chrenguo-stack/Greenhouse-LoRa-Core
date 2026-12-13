#include <greenhouse_lora/window.hpp>
#include "utf8.hpp"
#include <stdexcept>
#include <utility>

namespace greenhouse_lora::v1 {
ReceiveWindow::ReceiveWindow(NodeId node, Kind direction)
    : node_(std::move(node)), direction_(direction) {
    if (node_.value.empty() || node_.value.size() > 32 || !detail::utf8(node_.value) ||
        (direction != Kind::request && direction != Kind::receipt))
        throw std::invalid_argument("invalid receive stream");
}

Result ReceiveWindow::register_session(Session session) {
    if (session == Session{0} || session < session_) return Result::session;
    if (session > session_) {
        for (auto& slot : slots_) slot.bytes.clear();
        highest_ = 0;
        session_ = session;
    }
    return Result::ok;
}

Result ReceiveWindow::receive(std::string_view raw, Path path, Frame& out) {
    Frame frame;
    if (auto r = decode(raw, frame); r != Result::ok) return r;
    if (frame.kind() != direction_) return Result::kind;
    if (frame.command.key.node.value != node_.value) return Result::wrong_node;
    if (path != Path::current) return Result::stale_path;
    if (frame.session != session_) return Result::session;

    const auto seq = static_cast<std::uint32_t>(frame.sequence);
    if (seq <= highest_ && highest_ - seq >= slots_.size()) return Result::too_old;
    // Distinct positions in the live interval cannot share a slot.
    auto& slot = slots_[seq % slots_.size()];
    if (!slot.bytes.empty() && slot.sequence == frame.sequence)
        return slot.bytes == raw ? Result::duplicate : Result::conflict;
    slot.bytes = raw;
    slot.sequence = frame.sequence;
    if (seq > highest_) highest_ = seq;
    out = std::move(frame);
    return Result::ok;
}
} // namespace greenhouse_lora::v1
