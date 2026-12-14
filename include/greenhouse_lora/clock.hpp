#pragma once

#include "types.hpp"
#include <cstdint>

namespace greenhouse_lora {
class Clock {
public:
    virtual ~Clock() = default;
    // Nondecreasing virtual steps within one time domain.
    [[nodiscard]] virtual Tick now() const noexcept = 0;
};

// Leaves out unchanged on overflow.
[[nodiscard]] Status checked_add(Tick start, std::uint64_t steps, Tick& out) noexcept;
} // namespace greenhouse_lora
