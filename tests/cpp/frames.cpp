#include <greenhouse_lora/frames.hpp>
#include <greenhouse_lora/stream.hpp>
#include <greenhouse_lora/window.hpp>

#include <cstdlib>
#include <iostream>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

using namespace greenhouse_lora;
using namespace greenhouse_lora::v1;

#define CHECK(expr) do { if (!(expr)) { \
    std::cerr << __FILE__ << ':' << __LINE__ << ": " #expr << '\n'; \
    std::exit(EXIT_FAILURE); \
} } while (false)

std::string unhex(const std::string& hex) {
    CHECK(hex.size() % 2 == 0);
    std::string raw;
    for (std::size_t i = 0; i < hex.size(); i += 2)
        raw += static_cast<char>(std::stoul(hex.substr(i, 2), nullptr, 16));
    return raw;
}

Frame sample() {
    return {Session{1}, Sequence{0}, Attempt{1},
            {{NodeId{"n"}, CommandId{0}}, "GL", WireTime{0}, WireTime{10}}, std::nullopt};
}

std::string wire(const Frame& f) {
    std::string raw;
    CHECK(encode(f, raw) == Result::ok);
    return raw;
}

std::string_view name(Result r) {
    switch (r) {
    case Result::length: return "length";
    case Result::magic: return "magic";
    case Result::version: return "version";
    case Result::kind: return "kind";
    case Result::crc: return "crc";
    case Result::session: return "session";
    case Result::attempt: return "attempt";
    case Result::validity: return "validity";
    case Result::request_time: return "request_time";
    case Result::receipt_time: return "receipt_time";
    case Result::node_length: return "node_length";
    case Result::payload: return "payload";
    case Result::utf8: return "utf8";
    default: return {};
    }
}

void vectors() {
    std::string reason, hex;
    unsigned valid = 0, invalid = 0, prefixes = 0, flips = 0, splits = 0;
    while (std::cin >> reason >> hex) {
        auto raw = unhex(hex);
        Frame out = sample();
        auto result = decode(raw, out);
        if (reason != "ok") {
            CHECK(result != Result::ok && name(result) == reason);
            CHECK(wire(out) == wire(sample()));
            ++invalid;
            continue;
        }
        CHECK(result == Result::ok);
        std::uint32_t s, seq, id, start, end;
        std::uint16_t attempt;
        std::string node, payload;
        std::int64_t when;
        CHECK(std::cin >> s >> seq >> attempt >> node >> id >> start >> end >> payload >> when);
        Frame expected{Session{s}, Sequence{seq}, Attempt{attempt},
                       {{NodeId{unhex(node)}, CommandId{id}}, unhex(payload),
                        WireTime{start}, WireTime{end}}, std::nullopt};
        if (when >= 0) expected.executed_at = static_cast<WireTime>(when);
        CHECK(wire(expected) == raw && wire(out) == raw);
        CHECK(out.session == expected.session && out.sequence == expected.sequence);
        CHECK(out.attempt == expected.attempt && out.executed_at == expected.executed_at);
        CHECK(out.command.key == expected.command.key && out.command.payload == unhex(payload));
        CHECK(out.command.issued == WireTime{start} && out.command.expires == WireTime{end});
        ++valid;
        for (std::size_t i = 0; i < raw.size(); ++i) {
            CHECK(decode(raw.substr(0, i), out) != Result::ok);
            ++prefixes;
            for (int bit = 0; bit < 8; ++bit) {
                auto bad = raw;
                bad[i] ^= 1 << bit;
                CHECK(decode(bad, out) != Result::ok);
                ++flips;
            }
        }
        for (std::size_t i = 0; i <= raw.size(); ++i) {
            RxStream rx;
            auto bad = raw;
            bad.back() ^= 1;
            auto a = rx.feed(Tick{1}, bad + raw.substr(0, i));
            auto b = rx.feed(Tick{2}, raw.substr(i));
            CHECK(a.frames.size() + b.frames.size() == 1);
            CHECK((a.frames.empty() ? b : a).frames.front() == raw);
            CHECK(rx.buffered() == 0);
            ++splits;
        }
    }
    CHECK(valid == 5 && invalid == 16 && prefixes == 310 && flips == 2480 && splits == 315);
}

void fields() {
    auto f = sample();
    std::string out = "unchanged";
    for (auto bad : {"\x80", "\xc0\x80", "\xe0\x9f\x80", "\xed\xa0\x80",
                     "\xf0\x80\x80\x80", "\xf4\x90\x80\x80", "\xf5\x80\x80\x80", "\xe2\x82"}) {
        f.command.payload = bad;
        CHECK(encode(f, out) == Result::utf8);
    }
    f.command.payload = std::string("\0", 1) + "\xf4\x8f\xbf\xbf";
    auto raw = wire(f);
    Frame decoded{};
    CHECK(decode(raw, decoded) == Result::ok && decoded.command.payload == f.command.payload);
    f.executed_at = WireTime{10};
    CHECK(encode(f, out) == Result::receipt_time);
    f = sample();
    f.attempt = Attempt{0};
    CHECK(encode(f, out) == Result::attempt);
    f = sample();
    f.session = Session{0};
    CHECK(encode(f, out) == Result::session);
    f = sample();
    f.command.payload.assign(91, 'x');
    CHECK(encode(f, out) == Result::payload);
    CHECK(out == "unchanged");
}

void stream() {
    const auto raw = wire(sample());
    try {
        RxStream invalid(0);
        CHECK(false);
    } catch (const std::invalid_argument&) {}
    RxStream rx;
    CHECK(rx.feed(Tick{1}, std::string(50000, 'x') + "G").frames.empty());
    CHECK(rx.buffered() == 1);
    auto batch = rx.feed(Tick{1}, raw.substr(1) + raw + "tail");
    CHECK(batch.frames == std::vector<std::string>({raw, raw}));
    auto hidden = raw.substr(0, 16);
    hidden[5] = static_cast<char>(128);
    CHECK(rx.feed(Tick{2}, hidden + raw).frames.empty());
    CHECK(rx.feed(Tick{5}).frames.empty());
    CHECK(rx.feed(Tick{4}, raw).status == Status::invalid_argument);
    auto next = sample();
    next.sequence = Sequence{1};
    batch = rx.feed(Tick{6}, wire(next));
    CHECK(batch.timed_out && batch.frames == std::vector<std::string>({raw, wire(next)}));
    CHECK(rx.feed(Tick{7}, raw.substr(0, 10)).frames.empty());
    CHECK(rx.feed(Tick{11}, raw.substr(10)).frames.empty());
    // The late suffix starts another candidate at the payload's GL.
    CHECK(rx.buffered() == 6);
    CHECK(rx.feed(Tick{15}).timed_out && rx.buffered() == 0);
    for (char byte : raw) {
        batch = rx.feed(Tick{16}, std::string(1, byte));
        CHECK(rx.buffered() <= 128);
    }
    CHECK(batch.frames == std::vector<std::string>{raw});
}

void history_oracle() {
    // Compare circular reuse against an unpruned history on the host.
    ReceiveWindow w(NodeId{"n"}, Kind::request);
    CHECK(w.register_session(Session{1}) == Result::ok);
    std::map<std::uint32_t, std::string> history;
    std::mt19937 rng(61);
    Frame out{};
    for (std::uint32_t i = 0; i < 1000; ++i) {
        const std::uint32_t seq = i + 96 - rng() % 97;
        auto f = sample();
        f.sequence = Sequence{seq};
        if (rng() % 2) f.attempt = Attempt{2};
        const auto raw = wire(f);
        Result expected = Result::ok;
        if (!history.empty() && seq + 64 <= history.rbegin()->first)
            expected = Result::too_old;
        else if (history.count(seq))
            expected = history.at(seq) == raw ? Result::duplicate : Result::conflict;
        else
            history.emplace(seq, raw);
        CHECK(w.receive(raw, Path::current, out) == expected);
    }
}

void window() {
    history_oracle();
    ReceiveWindow w(NodeId{"n"}, Kind::request);
    Frame out{};
    auto f = sample();
    auto accept = [&](Path path = Path::current) { return w.receive(wire(f), path, out); };
    CHECK(accept() == Result::session);
    CHECK(w.register_session(Session{0}) == Result::session);
    CHECK(w.register_session(Session{1}) == Result::ok);
    f.sequence = Sequence{1000};
    auto corrupt = wire(f);
    corrupt.back() ^= 1;
    CHECK(w.receive(corrupt, Path::current, out) == Result::crc);
    CHECK(accept(Path::rejected) == Result::stale_path);
    f.executed_at = WireTime{0};
    CHECK(accept() == Result::kind);
    f = sample();
    f.sequence = Sequence{64};
    CHECK(accept(Path::rejected) == Result::stale_path);
    CHECK(accept() == Result::ok);
    CHECK(w.register_session(Session{1}) == Result::ok);
    CHECK(accept() == Result::duplicate);
    f.attempt = Attempt{2};
    CHECK(accept() == Result::conflict);
    f = sample();
    CHECK(accept() == Result::too_old);
    f.sequence = Sequence{1};
    CHECK(accept() == Result::ok);
    f.sequence = Sequence{65};
    CHECK(accept() == Result::ok);
    f.sequence = Sequence{1};
    CHECK(accept() == Result::too_old);
    f.sequence = Sequence{UINT32_MAX};
    f.command.key.node.value = "other";
    CHECK(accept() == Result::wrong_node);
    f.command.key.node.value = "n";
    f.session = Session{2};
    CHECK(accept() == Result::session);
    f.session = Session{1};
    f.sequence = Sequence{65};
    CHECK(accept() == Result::duplicate);
    f.sequence = Sequence{UINT32_MAX};
    CHECK(accept() == Result::ok);
    f.sequence = Sequence{0};
    CHECK(accept() == Result::too_old);
    CHECK(w.register_session(Session{UINT32_MAX}) == Result::ok);
    CHECK(w.register_session(Session{1}) == Result::session);
    CHECK(accept() == Result::session);
    f.session = Session{UINT32_MAX};
    CHECK(accept() == Result::ok && out.sequence == Sequence{0});
}

void compare() {
    std::string hex;
    constexpr char digits[] = "0123456789abcdef";
    while (std::cin >> hex) {
        Frame f;
        const auto result = decode(hex == "-" ? "" : unhex(hex), f);
        if (result == Result::ok) {
            for (unsigned char b : wire(f)) std::cout << digits[b >> 4] << digits[b & 15];
        } else {
            std::cout << name(result);
        }
        std::cout << '\n';
    }
}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    const std::string suite = argv[1];
    if (suite == "vectors") vectors();
    else if (suite == "compare") compare();
    else if (suite == "fields") fields();
    else if (suite == "stream") stream();
    else if (suite == "window") window();
    else return EXIT_FAILURE;
}
