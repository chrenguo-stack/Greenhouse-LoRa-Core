#pragma once
#include "recovery.hpp"
#include "samples.hpp"

namespace greenhouse_lora::sample {
// Bytes consumed outside the protocol frame, for the selected module packet size.
struct LinkBudget {
    std::size_t slot, extra;
    [[nodiscard]] std::size_t available() const noexcept;
    [[nodiscard]] std::size_t samples() const noexcept;
    [[nodiscard]] bool forwarded(std::size_t d2_bytes) const noexcept;
};

// One exclusive directory per node and role. Reopen with a newer session and
// the same installation floor. Only trusted delivery evidence may retire a batch.
class Store final {
public:
    Store(const std::filesystem::path&, experiment::Open, Provision, Role, LinkBudget);
    ~Store();
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    bool ready() const noexcept { return ready_; }
    [[nodiscard]] std::string offer() const;
    [[nodiscard]] Result negotiate(std::string_view peer);
    [[nodiscard]] Result enqueue(std::uint64_t time, std::uint8_t clock,
                                 const std::vector<Item>& items, std::uint64_t& assigned);
    [[nodiscard]] std::optional<std::vector<std::uint64_t>> pending_ids() const;
    [[nodiscard]] Result seal(std::uint64_t id, const Notice&, std::string& packet);
    // id selects the expected pending batch. Only a valid receipt can retire it.
    [[nodiscard]] Result confirm(std::uint64_t id, const Router&, const GatewayId& trusted_source,
                                 std::string_view receipt);
    // ok: new batch and receipt. duplicate: receipt only. Other results clear receipt.
    [[nodiscard]] Result receive(const Router&, const GatewayId& trusted_source,
                                 std::string_view packet, Batch&, std::string& receipt);
    [[nodiscard]] std::optional<Batch> lookup(std::uint64_t id) const;
    void write_limit(std::size_t bytes) noexcept { limit_ = bytes; }
private:
    Endpoint endpoint_;
    std::unique_ptr<detail::Snapshot> file_;
    std::optional<std::uint64_t> next_;
    std::map<std::uint64_t,std::string> pending_;
    bool ready_ = false;
    std::size_t limit_ = SIZE_MAX;
    std::optional<std::string> proof(const Notice&, const std::string& body) const;
    bool commit();
    void restore(std::string_view);
};
} // namespace greenhouse_lora::sample
