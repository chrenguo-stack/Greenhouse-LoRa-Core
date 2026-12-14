#include "utf8.hpp"
#include <greenhouse_lora/frames.hpp>
#include <utility>

namespace greenhouse_lora::v1 {
namespace {
constexpr std::size_t overhead = 37;
constexpr std::size_t text_offset = overhead - 4;

std::uint32_t read(std::string_view data, std::size_t offset, unsigned width = 4) {
    std::uint32_t value = 0;
    for (unsigned i = 0; i < width; ++i)
        value = (value << 8) | static_cast<unsigned char>(data[offset + i]);
    return value;
}

void append(std::string& data, std::uint32_t value, unsigned width = 4) {
    while (width != 0) {
        --width;
        data.push_back(static_cast<char>((value >> (8 * width)) & 0xff));
    }
}

std::uint32_t crc32(std::string_view bytes) {
    std::uint32_t crc = 0xffffffffu;
    for (unsigned char byte : bytes) {
        crc ^= byte;
        for (int i = 0; i < 8; ++i)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
    }
    return ~crc;
}

Result fields(const Frame& f) {
    if (f.session == Session{0}) return Result::session;
    if (f.attempt == Attempt{0}) return Result::attempt;
    const auto& c = f.command;
    if (c.issued >= c.expires) return Result::validity;
    if (f.executed_at && (*f.executed_at < c.issued || *f.executed_at >= c.expires))
        return Result::receipt_time;
    return Result::ok;
}

Result text_fields(std::string_view node, std::string_view payload) {
    if (node.empty() || node.size() > 32) return Result::node_length;
    if (payload.empty() || payload.size() > max_length - overhead - node.size())
        return Result::payload;
    return detail::utf8(node) && detail::utf8(payload) ? Result::ok : Result::utf8;
}
} // namespace

Result encode(const Frame& f, std::string& out) {
    const auto& c = f.command;
    const auto& node = c.key.node.value;
    if (auto r = fields(f); r != Result::ok) return r;
    if (auto r = text_fields(node, c.payload); r != Result::ok) return r;

    std::string data = "GL";
    data.push_back(1);
    data.push_back(static_cast<char>(f.kind()));
    append(data, static_cast<std::uint32_t>(overhead + node.size() + c.payload.size()), 2);
    append(data, static_cast<std::uint32_t>(f.session));
    append(data, static_cast<std::uint32_t>(f.sequence));
    append(data, static_cast<std::uint16_t>(f.attempt), 2);
    data.push_back(static_cast<char>(node.size()));
    append(data, static_cast<std::uint32_t>(c.key.number));
    append(data, static_cast<std::uint32_t>(c.issued));
    append(data, static_cast<std::uint32_t>(c.expires));
    append(data, static_cast<std::uint32_t>(f.executed_at.value_or(WireTime{0})));
    data += node;
    data += c.payload;
    append(data, crc32(data));
    out = std::move(data);
    return Result::ok;
}

Result decode(std::string_view raw, Frame& out) {
    if (raw.size() < min_length || raw.size() > max_length) return Result::length;
    if (raw.substr(0, 2) != "GL") return Result::magic;
    if (raw[2] != 1) return Result::version;
    if (read(raw, 4, 2) != raw.size()) return Result::length;
    const auto end = raw.size() - 4;
    if (crc32(raw.substr(0, end)) != read(raw, end)) return Result::crc;

    const auto kind = static_cast<Kind>(raw[3]);
    if (kind != Kind::request && kind != Kind::receipt) return Result::kind;
    Frame f;
    f.session = Session{read(raw, 6)};
    f.sequence = Sequence{read(raw, 10)};
    f.attempt = static_cast<Attempt>(read(raw, 14, 2));
    auto& c = f.command;
    c.key.number = CommandId{read(raw, 17)};
    c.issued = WireTime{read(raw, 21)};
    c.expires = WireTime{read(raw, 25)};
    const WireTime when{read(raw, 29)};
    if (kind == Kind::receipt) f.executed_at = when;
    if (auto r = fields(f); r != Result::ok) return r;
    if (kind == Kind::request && when != WireTime{0}) return Result::request_time;

    const auto n = static_cast<unsigned char>(raw[16]);
    if (n == 0 || n > 32) return Result::node_length;
    if (n >= raw.size() - overhead) return Result::payload;
    const auto node = raw.substr(text_offset, n);
    const auto payload = raw.substr(text_offset + n, raw.size() - overhead - n);
    if (auto r = text_fields(node, payload); r != Result::ok) return r;
    c.key.node.value = node;
    c.payload = payload;
    out = std::move(f);
    return Result::ok;
}
} // namespace greenhouse_lora::v1
