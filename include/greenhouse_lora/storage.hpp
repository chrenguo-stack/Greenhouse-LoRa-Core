#pragma once

#include "types.hpp"
#include <optional>

namespace greenhouse_lora {
struct Record {
    Command command;
    std::optional<WireTime> executed_at; // Empty means pending, including after recovery.
};

// Single writer. Inputs borrowed for one call. Storage owns its copies.
class ExecutionStore {
public:
    virtual ~ExecutionStore() = default;
    // Only a new committed preparation returns ok. Never replay on an error.
    [[nodiscard]] virtual Status prepare(const Command& command) = 0;
    // Commit a pending record once, preserving the original execution time.
    [[nodiscard]] virtual Status complete(const CommandKey& key, WireTime when) = 0;
    // Recovery and query share this read-only entry. On failure leave out unchanged.
    [[nodiscard]] virtual Status lookup(const CommandKey& key, Record& out) const = 0;
};
} // namespace greenhouse_lora
