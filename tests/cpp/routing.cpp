#include <greenhouse_lora/routing.hpp>

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string>

using namespace greenhouse_lora;

#define CHECK(expr) do { if (!(expr)) { \
    std::cerr << __FILE__ << ':' << __LINE__ << ": " #expr << '\n'; \
    std::exit(EXIT_FAILURE); \
} } while (false)

std::string active(const Notice& n) {
    return n.gateway ? n.gateway->value : "-";
}

void trace() {
    RoutingConfig config;
    std::string node;
    unsigned steps;
    while (std::cin >> node >> config.window >> config.ttl >> config.failures
                    >> config.tolerance_db >> steps) {
        Router router(NodeId{node}, BootId{1}, Tick{0}, config);
        while (steps--) {
            std::uint64_t t;
            unsigned count;
            CHECK(std::cin >> t >> count);
            std::vector<Probe> probes(count);
            for (auto& p : probes) {
                std::string signal;
                CHECK(std::cin >> p.gateway.value >> p.round >> signal);
                if (signal != "x") p.signal = std::stoi(signal);
            }
            auto batch = router.advance(Tick{t}, BootId{1}, probes);
            CHECK(batch.status == Status::ok);
            for (const auto& row : batch.rows) {
                const auto& n = row.path;
                std::cout << n.node.value << ' ' << std::uint64_t(row.time) << ' '
                          << std::uint64_t(n.boot) << ' ' << std::uint64_t(n.version)
                          << ' ' << active(n) << ' ' << row.reason;
                for (const auto& id : row.eligible) std::cout << ' ' << id.value;
                std::cout << '\n';
            }
        }
    }
}

const GatewayId A{"A"}, B{"B"};
const NodeId node{"n"};

void authority() {
    Router r(node, BootId{1}, Tick{0});
    GatewayView a(node), b(node);
    unsigned tick = 0;
    auto step = [&](unsigned time, std::vector<Probe> probes = {}) {
        tick = time;
        CHECK(r.advance(Tick{time}, r.state().boot, probes).status == Status::ok);
    };
    auto send = [&](const GatewayId& source, const GatewayView& view) {
        const auto& seen = *view.state();
        const auto& n = r.state();
        const auto decision = r.admit(source, seen);
        std::cout << tick << ' ' << std::uint64_t(n.boot) << ' ' << std::uint64_t(n.version)
                  << ' ' << active(n) << ' ' << source.value << ' ' << std::uint64_t(seen.boot)
                  << ' ' << std::uint64_t(seen.version) << ' '
                  << (decision == Admission::allow ? "allow" :
                      decision == Admission::no_path ? "no_path" : "stale_path") << '\n';
    };
    step(0, {{A, 1, -50}, {B, 1, -70}});
    step(5);
    const auto first = r.state();
    CHECK(a.update(first) == Status::ok);
    send(A, a);
    step(6, {{A, 2, {}}});
    step(7, {{A, 3, {}}});
    const auto second = r.state();
    CHECK(b.update(second) == Status::ok);
    send(A, a);
    send(B, b);
    step(8, {{A, 4, -30}});
    send(B, b);
    step(9, {{B, 2, {}}});
    step(10, {{B, 3, {}}});
    send(A, a);
    send(B, b);
    const auto third = r.state();
    for (const auto& seen_a : {first, second, third}) {
        for (const auto& seen_b : {first, second, third}) {
            for (bool reverse : {false, true}) {
                auto check_a = [&] {
                    CHECK(r.admit(A, seen_a) == (seen_a.version == third.version
                          ? Admission::allow : Admission::stale_path));
                };
                if (!reverse) check_a();
                CHECK(r.admit(B, seen_b) == Admission::stale_path);
                if (reverse) check_a();
            }
        }
    }
    CHECK(a.update(third) == Status::ok);
    send(A, a);
    CHECK(r.restart(BootId{2}, Tick{10}) == Status::ok);
    CHECK(r.advance(Tick{10}, BootId{1}, {}).status == Status::invalid_argument);
    step(10, {{A, 1, -50}});
    send(A, a);
    step(15);
    send(A, a);
    CHECK(a.update(r.state()) == Status::ok);
    send(A, a);
    std::vector<Notice> notices{first, second, third};
    do {
        GatewayView view(node);
        for (const auto& notice : notices) {
            auto result = view.update(notice);
            CHECK(result == Status::ok || result == Status::already_exists);
        }
        CHECK(view.state()->version == third.version);
    } while (std::next_permutation(notices.begin(), notices.end(),
             [](const Notice& x, const Notice& y) { return x.version < y.version; }));
    CHECK(a.update(third) == Status::already_exists);
    auto conflict = r.state();
    conflict.gateway = B;
    CHECK(a.update(conflict) == Status::conflict);
    conflict = r.state();
    conflict.node.value = "other";
    CHECK(a.update(conflict) == Status::invalid_argument);
    CHECK(r.admit(A, conflict) == Admission::stale_path);
    CHECK(r.admit(B, *a.state()) == Admission::stale_path);
    CHECK(r.admit(A, *a.state()) == Admission::allow);
}

void ingress() {
    Router r(node, BootId{1}, Tick{0});
    CHECK(r.advance(Tick{0}, BootId{1}, {{A, 1, -50}, {B, 1, -70}}).status == Status::ok);
    CHECK(r.advance(Tick{5}, BootId{1}, {}).status == Status::ok);
    const auto old = r.state();
    CHECK(r.advance(Tick{6}, BootId{1}, {{A, 2, {}}, {A, 3, {}}}).status == Status::ok);
    for (auto kind : {v1::Kind::request, v1::Kind::receipt}) {
        v1::ReceiveWindow w(node, kind);
        CHECK(w.register_session(Session{1}) == v1::Result::ok);
        v1::Frame f{Session{1}, Sequence{1000}, Attempt{1},
                    {{node, CommandId{1}}, "sample", WireTime{1}, WireTime{20}}, {}};
        if (kind == v1::Kind::receipt) f.executed_at = WireTime{5};
        std::string raw;
        v1::Frame out;
        CHECK(v1::encode(f, raw) == v1::Result::ok);
        CHECK(r.receive(w, A, old, raw, out) == v1::Result::stale_path);
        f.sequence = Sequence{0};
        CHECK(v1::encode(f, raw) == v1::Result::ok);
        CHECK(r.receive(w, A, old, raw, out) == v1::Result::stale_path);
        CHECK(r.receive(w, B, r.state(), raw, out) == v1::Result::ok);
        CHECK(r.receive(w, B, r.state(), raw, out) == v1::Result::duplicate);
        const NodeId other{"other"};
        v1::ReceiveWindow foreign(other, kind);
        CHECK(foreign.register_session(Session{1}) == v1::Result::ok);
        f.command.key.node = other;
        CHECK(v1::encode(f, raw) == v1::Result::ok);
        CHECK(r.receive(foreign, B, r.state(), raw, out) == v1::Result::stale_path);
        Router peer(other, BootId{1}, Tick{0});
        CHECK(peer.advance(Tick{0}, BootId{1}, {{B, 1, -50}}).status == Status::ok);
        CHECK(peer.advance(Tick{5}, BootId{1}).status == Status::ok);
        CHECK(peer.receive(foreign, B, peer.state(), raw, out) == v1::Result::ok);
    }
}

void limits() {
    RoutingConfig cfg;
    cfg.capacity = 1;
    Router r(node, BootId{1}, Tick{0}, cfg);
    CHECK(r.advance(Tick{0}, BootId{1}, {{A, 1, -50}, {B, 1, -70}}).status == Status::full);
    CHECK(r.advance(Tick{0}, BootId{1}, {{B, 1, -50}}).status == Status::ok);
    CHECK(r.advance(Tick{5}, BootId{1}, {}).status == Status::ok);
    CHECK(r.advance(Tick{5}, BootId{1}, {}).status == Status::invalid_argument);
    CHECK(r.restart(BootId{1}, Tick{6}) == Status::invalid_argument);
    CHECK(r.restart(BootId{2}, Tick{4}) == Status::invalid_argument);
    CHECK(r.advance(Tick{UINT64_MAX}, BootId{1}, {{B, 2, -70}}).status == Status::overflow);
    CHECK(r.advance(Tick{6}, BootId{1}, {}).status == Status::ok);
    CHECK(active(r.state()) == "B" && r.state().version == PathVersion{1});
}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    const std::string mode = argv[1];
    if (mode == "trace") trace();
    else if (mode == "authority") authority();
    else if (mode == "ingress") ingress();
    else if (mode == "limits") limits();
    else return EXIT_FAILURE;
}
