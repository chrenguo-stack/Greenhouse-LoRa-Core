#include <greenhouse_lora/dispatch.hpp>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <memory>
#include <stdexcept>
#include <utility>

namespace greenhouse_lora::experiment {
namespace {
constexpr int header_size = 6, tag_size = 16, overhead = header_size + tag_size;

void append(std::string& s, std::uint64_t value, unsigned width = 4) {
    while (width) s.push_back(static_cast<char>(value >> (8 * --width)));
}

bool usable(const Config& config, const Notice& path) {
    return path.node.value == config.node.value && path.gateway &&
           !path.gateway->value.empty() && path.gateway->value.size() <= 32;
}

// Inputs are bounded by the codec and fixed provisioning limits. Decrypted
// bytes stay private until GCM finalization has verified the entire tag.
std::optional<std::string> crypt(const Config& config, const Notice& path, v1::Kind kind,
                                 Session session, std::string_view header,
                                 std::string_view input, bool encrypt) {
    std::string context = "N3L-D2";
    append(context, config.domain);
    append(context, config.controller);
    append(context, config.generation);
    context.push_back(static_cast<char>(kind));
    context.push_back(static_cast<char>(config.node.value.size()));
    context += config.node.value;
    append(context, std::uint32_t(session));

    std::array<unsigned char, 32> key{};
    auto bytes = [](const char* p) { return reinterpret_cast<const unsigned char*>(p); };
    if (!HMAC(EVP_sha256(), config.root.data(), config.root.size(),
              bytes(context.data()), context.size(), key.data(), nullptr)) return {};

    std::string nonce(4, '\0');
    append(nonce, std::uint32_t(session));
    nonce += header.substr(2);
    std::string aad = context;
    aad += header;
    append(aad, std::uint64_t(path.boot), 8);
    append(aad, std::uint64_t(path.version), 8);
    aad.push_back(static_cast<char>(path.gateway->value.size()));
    aad += path.gateway->value;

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
    std::array<unsigned char, v1::max_length + EVP_MAX_BLOCK_LENGTH + tag_size> out{};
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
} // namespace

Dispatcher::Dispatcher(Config config, std::size_t capacity, Executor::Effect effect,
                       std::shared_ptr<Recovery> recovery)
    : config_(std::move(config)), capacity_(capacity), journal_(config_.node, capacity),
      recovery_(std::move(recovery)), effect_(std::move(effect)),
      requests_(config_.node, v1::Kind::request),
      receipts_(config_.node, v1::Kind::receipt) {
    if (!effect_) throw std::invalid_argument("missing effect");
    if (recovery_) {
        const auto& scope = recovery_->scope();
        if (scope.node.value != config_.node.value || scope.domain != config_.domain ||
            scope.controller != config_.controller)
            throw std::invalid_argument("recovery scope mismatch");
    }
    if (requests_.register_session(config_.requests.session) != v1::Result::ok ||
        receipts_.register_session(config_.receipts.session) != v1::Result::ok)
        throw std::invalid_argument("missing registered session");
}

Status Dispatcher::add(const Command& command, std::uint32_t timeout, Retry retry) {
    if (recovery_ && !recovery_->ready()) return Status::storage_error;
    if (revoked_ || command.key.node.value != config_.node.value || !timeout ||
        retry.max_retries == UINT16_MAX || validate(command) != Status::ok)
        return Status::invalid_argument;
    auto id = command.key.number;
    if (pending_.count(id)) return Status::already_exists;
    if (highest_ && id <= *highest_) return Status::conflict;
    if (pending_.size() >= capacity_) return Status::full;
    try {
        pending_.try_emplace(id, command, timeout, retry);
    } catch (const std::invalid_argument&) {
        return Status::invalid_argument;
    }
    highest_ = id;
    return Status::ok;
}

bool Dispatcher::remove(CommandId id) { return pending_.erase(id) != 0; }

std::optional<Outcome> Dispatcher::outcome(CommandId id) const {
    auto it = pending_.find(id);
    if (it == pending_.end()) return {};
    return it->second.tx.outcome();
}

bool Dispatcher::rotate(Config replacement) {
    if (replacement.node.value != config_.node.value ||
        replacement.domain != config_.domain || replacement.controller != config_.controller ||
        replacement.generation <= config_.generation ||
        replacement.requests.session <= config_.requests.session ||
        replacement.receipts.session <= config_.receipts.session) return false;
    // Both sessions are strictly newer than the registered nonzero values.
    (void)requests_.register_session(replacement.requests.session);
    (void)receipts_.register_session(replacement.receipts.session);
    config_ = std::move(replacement);
    revoked_ = false;
    return true;
}

std::optional<Packet> Dispatcher::poll(CommandId id, const Router& router, Sequence seq) {
    auto it = pending_.find(id);
    if (it == pending_.end() || !router.now() || router.state().node.value != config_.node.value)
        return {};
    auto path = router.state();
    const auto& stream = config_.requests;
    if (revoked_ || !stream.next || seq < *stream.next || !usable(config_, path) ||
        (recovery_ && (!recovery_->ready() || recovery_->boot() != path.boot)))
        path.gateway.reset();
    auto& entry = it->second;
    auto frame = entry.tx.poll(*router.now(), path, stream.session, seq);
    if (!frame) return {};
    auto packet = seal(*frame, path);
    if (packet && !entry.first_sent) entry.first_sent = router.now();
    return packet;
}

std::optional<Packet> Dispatcher::seal(const v1::Frame& f, const Notice& path) {
    auto& stream = f.kind() == v1::Kind::request ? config_.requests : config_.receipts;
    if (recovery_ && (!recovery_->ready() || recovery_->boot() != path.boot)) return {};
    if (revoked_ || !usable(config_, path) || f.command.key.node.value != config_.node.value ||
        f.session != stream.session || !stream.next || f.sequence < *stream.next) return {};
    std::string raw;
    if (v1::encode(f, raw) != v1::Result::ok) return {};

    // Reserve before crypto. A failed attempt burns this nonce too.
    auto seq = std::uint32_t(f.sequence);
    if (seq == UINT32_MAX) stream.next.reset();
    else stream.next = Sequence{seq + 1};
    std::string header = "D2";
    append(header, seq);
    auto body = crypt(config_, path, f.kind(), stream.session, header, raw, true);
    if (!body) return {};
    return Packet{header + *body, raw.size() + overhead > v1::max_length};
}

Decision Dispatcher::receive(const Router& router, const GatewayId& source,
                             v1::Kind expected, std::string_view packet,
                             std::optional<Time> trusted_time) {
    if (packet.size() < v1::min_length + overhead || packet.size() > v1::max_length + overhead ||
        packet.substr(0, 2) != "D2" ||
        (expected != v1::Kind::request && expected != v1::Kind::receipt)) return {"format"};
    if (revoked_) return {"revoked"};
    if (recovery_ && !recovery_->ready()) return {"storage_error"};
    const auto& path = router.state();
    if (!router.now() || !usable(config_, path) ||
        (recovery_ && path.boot != recovery_->boot())) return {"path"};
    const bool request = expected == v1::Kind::request;
    auto session = request ? config_.requests.session : config_.receipts.session;
    auto raw = crypt(config_, path, expected, session, packet.substr(0, header_size),
                     packet.substr(header_size), false);
    if (!raw) return {"auth"};
    if (router.admit(source, path) != Admission::allow) return {"path"};
    // v1 sequence is at offset 10. Never accept a different outer nonce.
    if (std::string_view(*raw).substr(10, 4) != packet.substr(2, 4)) return {"format"};
    v1::Frame f;
    auto& window = request ? requests_ : receipts_;
    auto result = router.receive(window, source, path, *raw, f);
    if (result != v1::Result::ok) return {"rejected", {}, result};
    if (request) {
        if (recovery_) return recovery_->accept(f.command, trusted_time, effect_);
        return Executor(journal_, std::ref(effect_)).accept(f.command, *router.now());
    }

    auto it = pending_.find(f.command.key.number);
    if (it == pending_.end()) return {"unowned"};
    auto& entry = it->second;
    if (!entry.tx.active(*router.now()) || !entry.first_sent || !f.executed_at ||
        static_cast<Tick>(*f.executed_at) < *entry.first_sent ||
        !entry.tx.confirm(router, source, f)) return {"mismatch"};
    return {"confirmed", entry.tx.executed()};
}
} // namespace greenhouse_lora::experiment
