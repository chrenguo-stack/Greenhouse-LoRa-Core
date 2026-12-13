#include <greenhouse_lora/dispatch.hpp>
#include <stdexcept>
#include <type_traits>

using namespace greenhouse_lora;
using namespace greenhouse_lora::experiment;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)
static_assert(!std::is_copy_constructible_v<Dispatcher>);

namespace {
const GatewayId A{"A"}, B{"B"};
const CommandId one{1}, two{2};
Config config(NodeId node = {"n"}) {
    return {3, 4, 5, node, {}, {Session{1}, Sequence{0}}, {Session{2}, Sequence{0}}};
}

struct Case {
    NodeId node;
    Router router;
    int effects = 0;
    Dispatcher d;
    explicit Case(NodeId id = {"n"})
        : node(id), router(node, BootId{1}, Tick{0}),
          d(config(node), 2, [this](const Command&){ ++effects; }) {
        step(0, {{A, 1, -50}, {B, 1, -70}});
        step(5);
    }
    void step(unsigned t, std::vector<Probe> probes = {}) {
        CHECK(router.advance(Tick{t}, router.state().boot, probes).status == Status::ok);
    }
    Command cmd(unsigned id) const {
        return {{node, CommandId{id}}, "sample", WireTime{5}, WireTime{20}};
    }
    v1::Frame reply(unsigned id, unsigned seq) const {
        return {Session{2}, Sequence{seq}, Attempt{1}, cmd(id), WireTime{6}};
    }
    v1::Frame request(unsigned id, unsigned seq) const {
        return {Session{1}, Sequence{seq}, Attempt{1}, cmd(id), {}};
    }
    std::string packet(v1::Frame f) {
        return d.seal(f, router.state()).value().bytes;
    }
    Decision ack(std::string_view p, GatewayId source = A) {
        return d.receive(router, source, v1::Kind::receipt, p);
    }
    Decision apply(std::string_view p, GatewayId source = A) {
        return d.receive(router, source, v1::Kind::request, p);
    }
    Packet start(unsigned id, unsigned timeout = 6, Retry retry = {}) {
        CHECK(d.add(cmd(id), timeout, retry) == Status::ok);
        return d.poll(CommandId{id}, router, Sequence{id}).value();
    }
};

void ownership() {
    for (unsigned first : {1u, 2u}) {
        Case c, other({"m"});
        c.start(1);
        c.start(2);
        other.start(1);
        CHECK(c.d.add(c.cmd(1), 9) == Status::already_exists);
        CHECK(c.d.add(c.cmd(3), 1) == Status::full);
        c.step(7);
        other.step(7);
        auto a = c.packet(c.reply(1, 8)), b = c.packet(c.reply(2, 9));
        auto& p = first == 1 ? a : b;
        CHECK(c.ack(p, B).action == "path");
        CHECK(c.ack(p).executed == WireTime{6});
        CHECK(c.ack(p).frame == v1::Result::duplicate);
        CHECK(c.d.outcome(CommandId{3-first}) == Outcome::pending);
        CHECK(other.ack(a).action == "auth");
        CHECK(other.ack(other.packet(other.reply(1, 8))).action == "confirmed");
        CHECK(c.ack(first == 1 ? b : a).action == "confirmed");
        CHECK(c.ack(c.packet(c.reply(1, 10))).action == "mismatch");
        CHECK(c.d.outcome(one) == Outcome::confirmed);
        CHECK(c.d.remove(one) && !c.d.remove(one));
        CHECK(c.d.add(c.cmd(1), 1) == Status::conflict);
        CHECK(c.ack(c.packet(c.reply(1, 11))).action == "unowned");
        CHECK(!c.d.outcome(one));
        CHECK(c.d.add(c.cmd(3), 1) == Status::ok);
    }
    Case c;
    c.start(1);
    c.step(7);
    auto unknown = c.packet(c.reply(2, 1));
    CHECK(c.ack(unknown).action == "unowned" && !c.d.outcome(two));
    CHECK(c.ack(unknown).frame == v1::Result::duplicate);
    auto f = c.reply(1, 2);
    f.command.payload = "changed";
    CHECK(c.ack(c.packet(f)).action == "mismatch");
    f = c.reply(1, 3);
    f.executed_at = WireTime{8};
    CHECK(c.ack(c.packet(f)).action == "mismatch");
    f = c.reply(1, 4);
    f.attempt = Attempt{2};
    CHECK(c.ack(c.packet(f)).action == "mismatch");
    CHECK(c.d.outcome(one) == Outcome::pending && c.d.remove(one));
    CHECK(c.ack(c.packet(c.reply(1, 5))).action == "unowned");
    Case delayed;
    delayed.step(7);
    delayed.start(1);
    CHECK(delayed.ack(delayed.packet(delayed.reply(1, 1))).action == "mismatch");
    auto on_time = delayed.reply(1, 2);
    on_time.executed_at = WireTime{7};
    CHECK(delayed.ack(delayed.packet(on_time)).action == "confirmed");
    for (unsigned t : {10, 11, 12, 20}) {
        Case x;
        x.start(1, t == 20 ? 15 : 6);
        x.step(8, {{A, 2, -50}});
        x.step(11 > t ? t : 11, {{A, 3, -50}});
        if (t > 11) x.step(t);
        auto p = x.packet(x.reply(1, 9));
        CHECK((x.ack(p).action == "confirmed") == (t <= 11));
        CHECK(!x.d.poll(one, x.router, Sequence{2}));
        CHECK(x.d.outcome(one) == (t <= 11 ? Outcome::confirmed : Outcome::unknown));
        CHECK(x.ack(x.packet(x.reply(1, 10))).action == "mismatch");
    }
}

std::string hex(std::string_view bytes) {
    std::string result;
    for (unsigned char b : bytes) {
        result += "0123456789abcdef"[b >> 4];
        result += "0123456789abcdef"[b & 15];
    }
    return result;
}

void authentication() {
    Case c;
    c.start(2);
    c.step(7);
    auto request = c.packet(c.request(2, 9)), reply = c.packet(c.reply(2, 9));
    // Independent Python AESGCM vectors, synthetic all-zero root.
    CHECK(hex(request) == "443200000009d4e73286396017217d404175dadd6c3ec94424479554ddfee34e18dfb3160d76e39b66cb0d3d84ab55e9a5e52c5b4b4d9d6df859be6c4b38459b7621");
    CHECK(hex(reply) == "44320000000908ca77d8d9739358ce0ed668b5cf4edf615c6eadd1207f0905671b8ac5a30008f20bcb2e86279f11c12296070ecefb8b09375d21b758da4c944c9db5");
    CHECK(!c.d.seal(c.request(1, 9), c.router.state()));
    CHECK(!c.d.seal(c.reply(1, 8), c.router.state()));
    std::string raw;
    CHECK(v1::encode(c.request(2, 9), raw) == v1::Result::ok);
    CHECK(c.apply(raw).action == "format");
    CHECK(c.apply(std::string(151, 'x')).action == "format");
    for (unsigned i = 0; i < 6; ++i) {
        auto cfg = config();
        if (i == 0) ++cfg.domain;
        if (i == 1) ++cfg.controller;
        if (i == 2) ++cfg.generation;
        if (i == 3) ++cfg.root[0];
        if (i == 4) cfg.requests.session = Session{3};
        if (i == 5) cfg.node = NodeId{"m"};
        Dispatcher foreign(cfg, 1, [](const Command&){});
        auto f = c.request(2, 1000);
        f.session = cfg.requests.session;
        auto path = c.router.state();
        path.node = f.command.key.node = cfg.node;
        CHECK(c.apply(foreign.seal(f, path).value().bytes).action == "auth");
    }
    auto high = c.packet(c.request(2, 999));
    for (auto i : {2u, 7u, 43u, 65u}) {
        auto damaged = high;
        damaged[i] ^= 1;
        CHECK(c.apply(damaged).action == "auth");
    }
    CHECK(c.ack(high).action == "auth");
    CHECK(c.apply(high, B).action == "path");
    CHECK(c.effects == 0 && c.d.outcome(two) == Outcome::pending);
    CHECK(c.apply(request).action == "execute" && c.effects == 1);
    CHECK(c.apply(request).frame == v1::Result::duplicate);
    CHECK(c.apply(high).action == "cached" && c.effects == 1);
    CHECK(c.ack(reply).action == "confirmed");
    auto next = c.packet(c.request(3, 1000));
    c.d.revoke();
    CHECK(c.apply(next).action == "revoked" && c.effects == 1);
    CHECK(!c.d.seal(c.request(3, 1001), c.router.state()));
    auto replacement = config();
    CHECK(!c.d.rotate(replacement));
    ++replacement.generation;
    replacement.requests.session = Session{3};
    replacement.receipts.session = Session{4};
    CHECK(c.d.rotate(replacement));
    CHECK(c.apply(next).action == "auth");
    auto retry = c.request(2, 0);
    retry.session = Session{3};
    CHECK(c.apply(c.packet(retry)).action == "cached" && c.effects == 1);
    CHECK(c.d.outcome(two) == Outcome::confirmed);
    auto cfg = config();
    cfg.requests.next.reset();
    Dispatcher stopped(cfg, 1, [](const Command&){});
    CHECK(!stopped.seal(c.request(1, 1), c.router.state()));
    auto max = c.reply(1, UINT32_MAX);
    max.command.payload.assign(90, 'p');
    auto packet = stopped.seal(max, c.router.state()).value();
    CHECK(packet.bytes.size() == 150 && packet.over_budget);
    CHECK(!stopped.seal(c.reply(2, 0), c.router.state()));
}

void paths() {
    Case c;
    auto first = c.start(1, 2, Retry{1, 1});
    auto original = c.router.state();
    // Precompute a delayed, low-sequence receipt for the next grant. A path
    // change must not clear the history established by a valid higher frame.
    auto future = original;
    future.gateway = B;
    future.version = PathVersion{2};
    auto delayed = c.d.seal(c.reply(9, 0), future).value();
    CHECK(c.ack(c.packet(c.reply(9, 100))).action == "unowned");
    c.step(6, {{A, 2, {}}});
    CHECK(c.apply(first.bytes).action == "execute");
    c.step(7, {{A, 3, {}}});
    auto via_b = c.router.state();
    CHECK(via_b.gateway.value().value == "B");
    c.step(8);
    auto retry = c.d.poll(one, c.router, Sequence{2}).value();
    CHECK(c.apply(retry.bytes, B).action == "cached" && c.effects == 1);
    CHECK(c.ack(delayed.bytes, B).frame == v1::Result::too_old);
    CHECK(c.ack(c.packet(c.reply(1, 101)), B).action == "mismatch");
    auto current = c.reply(1, 102);
    current.attempt = Attempt{2};
    auto low = c.packet(current);
    current.sequence = Sequence{1000};
    CHECK(c.ack(c.d.seal(current, original).value().bytes, B).action == "auth");
    CHECK(c.ack(low, B).executed == WireTime{6});
    c.step(9, {{A, 4, -50}, {B, 2, {}}});
    c.step(10, {{B, 3, {}}});
    CHECK(c.router.state().gateway.value().value == "A");
    auto back = c.packet(c.request(1, 3));
    CHECK(c.apply(c.d.seal(c.request(2, 1000), original).value().bytes).action == "auth");
    CHECK(c.apply(back).action == "cached");
    auto before = c.router.state();
    CHECK(c.router.restart(BootId{2}, Tick{10}) == Status::ok);
    c.step(10, {{A, 1, -50}});
    c.step(15);
    auto fresh = c.packet(c.request(2, 1001));
    for (auto stale : {original, via_b, before}) {
        auto bad = c.d.seal(c.request(2, 2000 + unsigned(stale.version)), stale);
        CHECK(bad && c.apply(bad->bytes).action == "auth");
    }
    CHECK(c.apply(fresh).action == "execute" && c.effects == 2);
}
} // namespace

int main(int argc, char** argv) {
    CHECK(argc == 2);
    const std::string suite = argv[1];
    if (suite == "ownership") ownership();
    else if (suite == "authentication") authentication();
    else if (suite == "paths") paths();
    else throw std::invalid_argument("suite");
}
