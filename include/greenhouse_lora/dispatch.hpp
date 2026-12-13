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

struct Packet {
    std::string bytes;
    bool over_budget;
};

// One event loop and one instance per logical scope. Simulates both endpoints.
// Only trusted test producers may call seal. A gateway has no signing API.
class Dispatcher final {
public:
    Dispatcher(Config config, std::size_t capacity, Executor::Effect effect,
               std::shared_ptr<Recovery> recovery = {});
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
    void revoke() noexcept { revoked_ = true; }

private:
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
    bool revoked_ = false;
};
} // namespace greenhouse_lora::experiment
