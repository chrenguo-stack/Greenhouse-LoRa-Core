#include <greenhouse_lora/clock.hpp>
#include <greenhouse_lora/version.hpp>
#include <limits>

namespace greenhouse_lora {
std::string_view version() noexcept {
    return GREENHOUSE_LORA_VERSION;
}

Status validate(const Command& c) noexcept {
    constexpr std::size_t max_node = 32;
    constexpr std::size_t text_budget = 128 - 37;
    const auto size = c.key.node.value.size();
    if (size == 0 || size > max_node || c.payload.empty() ||
        c.payload.size() > text_budget - size || c.issued >= c.expires) {
        return Status::invalid_argument;
    }
    return Status::ok;
}

bool valid_at(const Command& c, Tick now) noexcept {
    return static_cast<Tick>(c.issued) <= now && now < static_cast<Tick>(c.expires);
}

Status checked_add(Tick start, std::uint64_t steps, Tick& out) noexcept {
    const auto value = static_cast<std::uint64_t>(start);
    if (steps > std::numeric_limits<std::uint64_t>::max() - value) {
        return Status::overflow;
    }
    out = Tick{value + steps};
    return Status::ok;
}
} // namespace greenhouse_lora
