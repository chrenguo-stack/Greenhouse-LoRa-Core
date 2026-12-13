#include "aead.hpp"
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <memory>

namespace greenhouse_lora::crypto {
namespace {
const unsigned char* bytes(const char* p) {
    return reinterpret_cast<const unsigned char*>(p);
}
} // namespace

std::optional<Key> mac(const Key& root, std::string_view input) {
    Key key{};
    if (!HMAC(EVP_sha256(), root.data(), root.size(), bytes(input.data()), input.size(),
              key.data(), nullptr)) return {};
    return key;
}

// Keep plaintext private until the entire authentication tag verifies.
std::optional<std::string> gcm(const Key& key, std::string_view nonce, std::string_view aad,
                               std::string_view input, bool encrypt) {
    constexpr std::size_t max_body = 128, tag_size = 16;
    if (nonce.size() != 12 || aad.size() > 256 ||
        (encrypt ? input.size() > max_body :
                   input.size() < tag_size || input.size() > max_body + tag_size)) return {};
    std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>
        ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    int count = 0, tail = 0;
    if (!ctx || EVP_CipherInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, key.data(),
                                  bytes(nonce.data()), encrypt) != 1 ||
        EVP_CipherUpdate(ctx.get(), nullptr, &count, bytes(aad.data()), aad.size()) != 1)
        return {};

    if (!encrypt) {
        std::string tag(input.substr(input.size() - tag_size));
        input.remove_suffix(tag_size);
        if (EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_TAG, tag_size, tag.data()) != 1)
            return {};
    }
    std::array<unsigned char, max_body + EVP_MAX_BLOCK_LENGTH + tag_size> out{};
    if (EVP_CipherUpdate(ctx.get(), out.data(), &count, bytes(input.data()), input.size()) != 1 ||
        EVP_CipherFinal_ex(ctx.get(), out.data() + count, &tail) != 1) return {};
    count += tail;
    if (encrypt) {
        if (EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, tag_size, out.data()+count) != 1)
            return {};
        count += tag_size;
    }
    return std::string(reinterpret_cast<const char*>(out.data()), count);
}
} // namespace greenhouse_lora::crypto
