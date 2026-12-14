#include <greenhouse_lora/dispatch.hpp>
#include <greenhouse_lora/time_sync.hpp>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <string>

using namespace greenhouse_lora;
using namespace greenhouse_lora::experiment;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

namespace {
struct Temp {
    char name[40] = "/tmp/n3l-tsync-XXXXXX";
    Temp() { CHECK(mkdtemp(name)); }
    ~Temp() { std::filesystem::remove_all(name); }
};
using K = v1::Kind;
const NodeId node{"n00"};
const GatewayId gw_a{"A"}, gw_b{"B"};
const GatewayTrust trust{{1}, {gw_a, gw_b}};
const Scope scope{3, 4, node, 4};

Config cfg(unsigned gen, unsigned char key_byte = 0) {
    std::array<unsigned char, 32> root{};
    root[0] = key_byte;
    return {3, 4, gen, node, root, {Session{gen}, Sequence{0}}, {Session{gen}, Sequence{0}}};
}

struct ActiveRoute : Router {
    ActiveRoute(BootId boot, const GatewayId& active)
        : Router(node, boot, Tick{0}, RoutingConfig{5, 100000, 1}) {
        CHECK(advance(Tick{0}, boot, {{active, 1, -50}}).status == Status::ok);
        CHECK(advance(Tick{5}, boot).status == Status::ok);
    }
};

std::string hop(unsigned gen, K kind, const Router& r, const GatewayId& gw, const Packet& p) {
    auto key = issue_forward_key(trust, cfg(gen), gw, kind).value();
    return forward_packet(key, r.state(), kind, p.bytes).value();
}

void test_vector_and_tamper() {
    ActiveRoute r(BootId{1}, gw_a);
    auto pkt = issue_time_sync(cfg(1), r.state(), 1, Time{1'700'000'000, 1});
    CHECK(pkt.has_value());
    CHECK(pkt->size() == 71);
    // Fixed HMAC-SHA256[:16] tail independently computed via Python stdlib hmac.
    const std::string expected_tag(
        "\xed\xbc\xb6\xc2\x2d\x64\x0e\x5e\x1f\x35\x5e\xab\x32\x93\x7d\xb2", 16);
    CHECK(pkt->substr(0, 3) == std::string("TS\x01", 3));
    CHECK(pkt->substr(pkt->size() - 16) == expected_tag);

    NodeClock clk(cfg(1));
    CHECK(!clk.now(10).has_value());
    // Every single-byte bit flip and truncation must be rejected without establishing an anchor.
    for (std::size_t i = 0; i < pkt->size(); ++i) {
        auto bad = *pkt;
        bad[i] ^= 1;
        CHECK(clk.apply(r, gw_a, bad, 10) != TimeSyncResult::ok);
        CHECK(!clk.now(10).has_value());
        CHECK(clk.apply(r, gw_a, pkt->substr(0, i), 10) == TimeSyncResult::length);
        CHECK(!clk.now(10).has_value());
    }
    CHECK(clk.apply(r, gw_a, *pkt + "x", 10) == TimeSyncResult::length);
    CHECK(!clk.now(10).has_value());

    // Wrong key, domain, node, gateway/path, boot, and over-large initial error.
    auto wrong_key = issue_time_sync(cfg(1, 7), r.state(), 1, Time{1'700'000'000, 1}).value();
    CHECK(clk.apply(r, gw_a, wrong_key, 10) == TimeSyncResult::auth);
    CHECK(clk.apply(r, gw_b, *pkt, 10) == TimeSyncResult::path);

    ActiveRoute r_boot2(BootId{2}, gw_a);
    CHECK(clk.apply(r_boot2, gw_a, *pkt, 10) == TimeSyncResult::path);

    auto bad_err = issue_time_sync(cfg(1), r.state(), 1, Time{1'700'000'000, 6});
    CHECK(bad_err.has_value());
    CHECK(clk.apply(r, gw_a, *bad_err, 10) == TimeSyncResult::invalid);
    CHECK(!clk.now(10).has_value());
}

void test_drift_expiry_replay_and_rollback() {
    ActiveRoute r(BootId{1}, gw_a);
    NodeClock clk(cfg(1)); // default: 50 ppm, max_age = 21600 s (6h), max_initial_error = 5 s

    auto s1 = issue_time_sync(cfg(1), r.state(), 1, Time{1000, 1}).value();
    CHECK(clk.apply(r, gw_a, s1, 100) == TimeSyncResult::ok);
    auto t0 = clk.now(100);
    CHECK(t0 && t0->estimate == 1000 && t0->error == 1);

    // Local monotonic backward must fail-closed.
    CHECK(!clk.now(99).has_value());
    auto s2_back = issue_time_sync(cfg(1), r.state(), 2, Time{1001, 1}).value();
    CHECK(clk.apply(r, gw_a, s2_back, 99) == TimeSyncResult::clock_backward);

    // Replay of same or older sync_seq must fail.
    CHECK(clk.apply(r, gw_a, s1, 110) == TimeSyncResult::replay);

    // After 2 hours (7200 s): drift = ceil(7200 * 50 / 1e6) = ceil(0.36) = 1 s => error = 2 s.
    auto t2h = clk.now(100 + 7200);
    CHECK(t2h && t2h->estimate == 1000 + 7200 && t2h->error == 2);

    // At exactly 6 hours (21600 s): drift = ceil(1.08) = 2 s => error = 3 s (still valid).
    auto t6h = clk.now(100 + 21600);
    CHECK(t6h && t6h->estimate == 1000 + 21600 && t6h->error == 3);

    // Past 6 hours (21601 s): expired -> fail-closed (nullopt).
    CHECK(!clk.now(100 + 21601).has_value());

    // Time rollback attempt while anchor is valid (at mono=200, lower bound = 1099).
    auto rollback = issue_time_sync(cfg(1), r.state(), 2, Time{1050, 1}).value();
    CHECK(clk.apply(r, gw_a, rollback, 200) == TimeSyncResult::rollback);
    // Anchor remains intact at mono=200.
    auto intact = clk.now(200);
    CHECK(intact && intact->estimate == 1100);

    // Valid resync after 6h expiry restores trusted time.
    auto s3 = issue_time_sync(cfg(1), r.state(), 3, Time{1000 + 22000, 1}).value();
    CHECK(clk.apply(r, gw_a, s3, 100 + 22000) == TimeSyncResult::ok);
    auto restored = clk.now(100 + 22000);
    CHECK(restored && restored->estimate == 23000 && restored->error == 1);
}

void test_end_to_end_boot_powercycle_control() {
    Temp tmp;
    auto open = [&](const char* sub, Open mode) {
        return std::make_shared<Recovery>(std::filesystem::path(tmp.name) / sub, scope, mode);
    };
    auto cs = open("ctrl", Open::install);
    auto ns = open("node", Open::install);
    ActiveRoute cr(ns->boot(), gw_a);
    ActiveRoute nr(ns->boot(), gw_a);
    unsigned effects = 0;
    auto effect = [&](const Command&) { ++effects; };

    auto tick_both = [](Router& r1, Router& r2, unsigned t) {
        CHECK(r1.advance(Tick{t}, r1.state().boot).status == Status::ok);
        CHECK(r2.advance(Tick{t}, r2.state().boot).status == Status::ok);
    };

    Dispatcher controller(cfg(1), 4, effect, cs, trust, ControlEnd::controller);
    std::string sync1;
    {
        Dispatcher endpoint(cfg(1), 4, effect, ns, trust, ControlEnd::node);
        NodeClock clock(cfg(1));

        // Command 1 valid in [1000, 1010), attempt timeout 2 s, up to 2 retries.
        tick_both(cr, nr, 1000);
        Command c1{{node, CommandId{1}}, "valve_open", WireTime{1000}, WireTime{1010}};
        CHECK(controller.add(c1, 2, Retry{2, 1}) == Status::ok);
        auto pkt1 = hop(1, K::request, cr, gw_a, controller.poll(CommandId{1}, cr, Sequence{0}).value());

        // 1) Cold boot without time sync: must fail-closed with "clock" and zero effects.
        auto d_unready = endpoint.receive(nr, gw_a, K::request, pkt1, clock.now(50));
        CHECK(d_unready.action == "clock" && effects == 0);

        // 2) T1 sends authenticated time sync over active gateway A at mono=53 -> epoch=1003±1.
        tick_both(cr, nr, 1003);
        sync1 = issue_time_sync(cfg(1), cr.state(), 1, Time{1003, 1}).value();
        CHECK(clock.apply(nr, gw_a, sync1, 53) == TimeSyncResult::ok);

        // Retried command 1 with new sequence now executes once (1003±1 is inside [1000, 1010)).
        auto pkt1_retry =
            hop(1, K::request, cr, gw_a, controller.poll(CommandId{1}, cr, Sequence{1}).value());
        auto d_ok = endpoint.receive(nr, gw_a, K::request, pkt1_retry, clock.now(53));
        CHECK(d_ok.action == "execute" && effects == 1);

        // 3) Simulate 6h+ without resync -> clock expires -> control command 2 blocked.
        tick_both(cr, nr, 23000);
        Command c2{{node, CommandId{2}}, "valve_close", WireTime{23000}, WireTime{23010}};
        CHECK(controller.add(c2, 2, Retry{1, 1}) == Status::ok);
        auto pkt2 = hop(1, K::request, cr, gw_a, controller.poll(CommandId{2}, cr, Sequence{2}).value());
        auto d_expired_clk = endpoint.receive(nr, gw_a, K::request, pkt2, clock.now(53 + 21601));
        CHECK(d_expired_clk.action == "clock" && effects == 1);
    }

    // 4) Simulate power cycle on RTC-less control node (reopen Recovery -> boot increments,
    //    new NodeClock starts unsynchronized, new session gen=2).
    ns.reset();
    ns = open("node", Open::resume);
    // Command 1 execution record survived power cycle on disk.
    CHECK(ns->lookup(CommandId{1}).has_value());
    ActiveRoute nr2(ns->boot(), gw_b); // Also switched to backup gateway B.
    ActiveRoute cr2(ns->boot(), gw_b);
    tick_both(cr2, nr2, 25000);
    Dispatcher controller2(cfg(2), 4, effect, cs, trust, ControlEnd::controller);
    Dispatcher endpoint2(cfg(2), 4, effect, ns, trust, ControlEnd::node);
    NodeClock clock2(cfg(2));

    Command c3{{node, CommandId{3}}, "fan_on", WireTime{25000}, WireTime{25010}};
    CHECK(controller2.add(c3, 2, Retry{2, 1}) == Status::ok);
    auto pkt3 =
        hop(2, K::request, cr2, gw_b, controller2.poll(CommandId{3}, cr2, Sequence{0}).value());
    // Before resync after power cycle -> rejected with "clock".
    CHECK(endpoint2.receive(nr2, gw_b, K::request, pkt3, clock2.now(10)).action == "clock");
    CHECK(effects == 1);

    // Stale sync from boot 1 / gen 1 rejected.
    CHECK(clock2.apply(nr2, gw_b, sync1, 10) != TimeSyncResult::ok);

    // Fresh T1 sync over backup gateway B restores control.
    tick_both(cr2, nr2, 25003);
    auto sync2 = issue_time_sync(cfg(2), cr2.state(), 1, Time{25003, 1}).value();
    CHECK(clock2.apply(nr2, gw_b, sync2, 13) == TimeSyncResult::ok);
    auto pkt3_retry =
        hop(2, K::request, cr2, gw_b, controller2.poll(CommandId{3}, cr2, Sequence{1}).value());
    auto d3 = endpoint2.receive(nr2, gw_b, K::request, pkt3_retry, clock2.now(13));
    CHECK(d3.action == "execute" && effects == 2);

    // Reusing old CommandId{1} after power cycle & resync must still be blocked by R1 high-water.
    Command c1_reused{{node, CommandId{1}}, "valve_open", WireTime{25000}, WireTime{25010}};
    auto d_reused = ns->accept(c1_reused, clock2.now(13), effect);
    CHECK(d_reused.action != "execute" && effects == 2);
}
} // namespace

int main() {
    test_vector_and_tamper();
    test_drift_expiry_replay_and_rollback();
    test_end_to_end_boot_powercycle_control();
    return 0;
}
