#pragma once

#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace greenhouse_lora::crypto {
using Key = std::array<unsigned char, 32>;
std::optional<Key> mac(const Key& root, std::string_view input);
std::optional<std::string> gcm(const Key& key, std::string_view nonce, std::string_view aad,
                               std::string_view input, bool encrypt);
} // namespace greenhouse_lora::crypto
