#pragma once

#include "routing.hpp"
#include <array>
#include <map>
#include <optional>
#include <string_view>
#include <vector>

namespace greenhouse_lora::sample {
// Experimental dictionary 1. Value = raw * 10^exponent only for quality 0.
struct Item {
    std::uint16_t metric;
    std::int32_t raw;
    std::int8_t exponent;
    std::uint8_t unit, quality;
};

struct Batch {
    std::uint64_t id, time;
    std::uint8_t clock;
    std::vector<Item> items;
};

bool operator==(const Item&, const Item&) noexcept;
bool operator==(const Batch&, const Batch&) noexcept;

enum class Role : std::uint8_t { node = 1, receiver = 2 };
enum class Result {
    ok, stopped, direction, incompatible, length, auth, path, invalid,
    exhausted, replay, duplicate, conflict, stale, full, storage
};

struct Capabilities {
    std::uint8_t minimum = 2, maximum = 2, dictionary = 1, features = 1, limit = 128;
};

struct Provision {
    std::uint32_t domain, controller, generation;
    NodeId node;
    std::array<unsigned char, 32> root;
    Session session;
    std::optional<Sequence> next;
    std::optional<std::uint64_t> first_batch;
};

// Single event loop. Provision a fresh session on restart. Never clone a sender.
class Endpoint final {
public:
    Endpoint(Provision, Role, Capabilities = {});
    Endpoint(const Endpoint&) = delete;
    Endpoint& operator=(const Endpoint&) = delete;
    [[nodiscard]] std::string offer() const;
    [[nodiscard]] Result negotiate(std::string_view peer);
    void pause() noexcept;
    [[nodiscard]] Result resume(std::string_view peer);
    // Both outputs stay unchanged on rejection.
    [[nodiscard]] Result seal(const Batch&, const Notice&, std::string& packet);
    [[nodiscard]] Result receive(const Router&, const GatewayId& trusted_source,
                                 std::string_view packet, Batch&);
    std::uint64_t rejected() const noexcept { return rejected_; }

private:
    friend class Store;
    enum class State { initial, active, paused };
    State state_ = State::initial;
    Provision provision_;
    Role role_;
    Capabilities caps_;
    std::string context_, peer_, aad_;
    std::size_t limit_ = 0;
    std::uint64_t rejected_ = 0;
    std::optional<std::uint32_t> highest_;
    std::uint64_t seen_ = 0;
    std::map<std::uint64_t, std::string> history_;

    Result receive_impl(const Router&, const GatewayId&, std::string_view, Batch&,
                        bool include_duplicate);
    Result reject(Result) noexcept;
    Result check(std::uint64_t id, std::string_view body) const;
    void remember(std::uint64_t id, std::string body);
    bool fresh(std::uint32_t seq) const;
    void mark(std::uint32_t seq);
};
} // namespace greenhouse_lora::sample
