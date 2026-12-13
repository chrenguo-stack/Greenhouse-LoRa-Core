#pragma once

#include "transactions.hpp"
#include <array>
#include <filesystem>
#include <memory>

namespace greenhouse_lora::detail { class Snapshot; }

namespace greenhouse_lora::experiment {
struct Time {
    std::uint64_t estimate, error;
};
struct Scope {
    std::uint32_t domain, controller;
    NodeId node;
    std::size_t capacity;
};
enum class Open { install, resume };
enum class Counter { command, sequence, session };

[[nodiscard]] std::optional<std::uint64_t> successor(std::uint64_t value);

// Linux host only. Trusted single writer, one owner per directory. Do not
// share across fork. Use a fresh authorized session after reopening.
class Recovery final {
public:
    using Checkpoint = std::function<void(Cut)>;
    Recovery(const std::filesystem::path&, Scope, Open);
    ~Recovery();
    Recovery(const Recovery&) = delete;
    Recovery& operator=(const Recovery&) = delete;
    const Scope& scope() const noexcept { return scope_; }
    bool ready() const noexcept { return !isolated_; }
    BootId boot() const noexcept { return BootId{boot_}; }
    [[nodiscard]] std::optional<PathVersion> next_path();
    // Returns first value of a committed block. Never reclaim an unused tail.
    [[nodiscard]] std::optional<std::uint32_t> reserve(Counter, std::uint32_t count);
    // Consume only the exact next session, never burn a successor on stale provisioning.
    [[nodiscard]] bool claim_session(Session expected);
    [[nodiscard]] bool latest_session(Session) const noexcept;
    [[nodiscard]] std::optional<Record> lookup(CommandId) const;
    [[nodiscard]] Decision accept(const Command&, std::optional<Time>, const Executor::Effect&,
                                  const Checkpoint& checkpoint = {});
    // Synthetic per-file write quota. A failed commit latches isolation.
    void write_limit(std::size_t bytes) noexcept { limit_ = bytes; }
private:
    Scope scope_;
    std::unique_ptr<detail::Snapshot> file_;
    std::size_t limit_ = SIZE_MAX;
    bool isolated_ = false, executing_ = false;
    std::uint64_t boot_ = 0, path_ = 0, low_ = 0, center_ = 0, high_ = 0;
    std::array<std::uint64_t, 3> next_{0, 0, 1};
    std::uint64_t accepted_ = 0; // one past the highest prepared command
    std::map<CommandId, Record> records_;

    std::string encode() const;
    void restore(std::string_view);
    bool commit();
};
} // namespace greenhouse_lora::experiment
