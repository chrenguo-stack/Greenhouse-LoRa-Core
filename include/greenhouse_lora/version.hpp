#pragma once

#include <string_view>

namespace greenhouse_lora {
// Library version with static lifetime, independent of frame versions.
[[nodiscard]] std::string_view version() noexcept;
} // namespace greenhouse_lora
