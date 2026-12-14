#pragma once

#include <string_view>

namespace greenhouse_lora::v1::detail {
inline bool utf8(std::string_view text) {
    std::size_t i = 0;
    while (i < text.size()) {
        const unsigned char first = text[i++];
        if (first < 0x80) continue;
        if (first < 0xc2 || first > 0xf4) return false;
        const unsigned count = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
        if (text.size() - i < count) return false;
        // Exclude overlong sequences, surrogates and values beyond U+10FFFF.
        const unsigned char second = text[i];
        if ((first == 0xe0 && second < 0xa0) || (first == 0xed && second >= 0xa0) ||
            (first == 0xf0 && second < 0x90) || (first == 0xf4 && second >= 0x90))
            return false;
        for (unsigned j = 0; j < count; ++j)
            if ((text[i++] & 0xc0) != 0x80) return false;
    }
    return true;
}
} // namespace greenhouse_lora::v1::detail
