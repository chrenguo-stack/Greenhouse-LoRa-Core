#pragma once

#include "recovery.hpp"
#include <memory>
#include <array>

namespace greenhouse_lora::experiment {
// Trusted, synthetic provisioning. Missing next means continuity is unknown.
struct Stream {
    Session session;
    std::optional<Sequence> next;
};

struct Config {
    std::uint32_t domain, controller, generation;
    NodeId node;
    std::array<unsigned char, 32> root;
    Stream requests, receipts;
};

// Provisioning authority only. Gateways receive one derived key per direction.
using ForwardKey = std::array<unsigned char, 32>;
struct GatewayTrust {
    ForwardKey root;
    std::array<GatewayId, 2> gateways;
};
inline constexpr std::size_t proof_size = 16;
[[nodiscard]] std::optional<ForwardKey> issue_forward_key(
    const GatewayTrust&, const Config&, const GatewayId&, v1::Kind);
[[nodiscard]] std::optional<std::string> forward_packet(
    const ForwardKey&, const Notice&, v1::Kind, std::string_view d2);

struct Packet {
    std::string bytes;
    bool over_budget;
};

// Omit the role only for the original combined test fixture.
enum class ControlEnd { controller, node };

// One trusted event loop per endpoint. Never clone a sender for a session.
// Only trusted test producers may call seal. A gateway has no signing API.
class Dispatcher final {
public:
    Dispatcher(Config config, std::size_t capacity, Executor::Effect effect,
               std::shared_ptr<Recovery> recovery = {});
    // Strict profile: persistent generation, mandatory proof on every receive.
    Dispatcher(Config, std::size_t, Executor::Effect, std::shared_ptr<Recovery>, GatewayTrust,
               std::optional<ControlEnd> end = {});
    Dispatcher(const Dispatcher&) = delete;
    Dispatcher& operator=(const Dispatcher&) = delete;

    [[nodiscard]] Status add(const Command&, std::uint32_t timeout, Retry retry = {});
    [[nodiscard]] bool remove(CommandId);
    [[nodiscard]] std::optional<Outcome> outcome(CommandId) const;
    [[nodiscard]] std::optional<Packet> poll(CommandId, const Router&, Sequence);
    [[nodiscard]] std::optional<Packet> seal(const v1::Frame&, const Notice&);
    [[nodiscard]] Decision receive(const Router&, const GatewayId& trusted_source,
                                   v1::Kind expected, std::string_view packet,
                                   std::optional<Time> trusted_time = {});
    [[nodiscard]] bool rotate(Config replacement);
    void revoke() noexcept;
    // Trusted management input only. Scope capacity is not part of identity.
    [[nodiscard]] bool revoke_if_current(const Scope&, Session) noexcept;

private:
    bool revoked() const noexcept;
    bool boot_matches(const Notice&) const noexcept;
    std::optional<Packet> seal_frame(const v1::Frame&, const Notice&);
    Config config_;
    std::size_t capacity_;
    MemoryJournal journal_;
    std::shared_ptr<Recovery> recovery_;
    Executor::Effect effect_;
    v1::ReceiveWindow requests_, receipts_;
    struct Entry {
        Entry(const Command& c, std::uint32_t timeout, Retry retry) : tx(c, timeout, retry) {}
        Transaction tx;
        std::optional<Tick> first_sent;
    };
    std::map<CommandId, Entry> pending_;
    std::optional<CommandId> highest_;
    std::optional<GatewayTrust> trust_;
    std::optional<ControlEnd> end_;
    bool revoked_ = false;
};
} // namespace greenhouse_lora::experiment
