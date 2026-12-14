// DESIGN-05 Q-V1.2 host replay using real Router, Dispatcher, sample::Endpoint, and TS1 NodeClock.
#include <greenhouse_lora/dispatch.hpp>
#include <greenhouse_lora/samples.hpp>
#include <greenhouse_lora/time_sync.hpp>
#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace greenhouse_lora;
using experiment::Config;
using experiment::Dispatcher;
using experiment::NodeClock;
using experiment::Time;
using experiment::TimeSyncResult;
using experiment::issue_time_sync;

namespace {
using TickU = std::uint32_t;
constexpr TickU SECOND = 40;
constexpr TickU probe_ttl = 5000; // 125 s
constexpr TickU origin = 5;
constexpr TickU storage_ticks = 2; // 50 ms per R1 commit
constexpr std::uint64_t base_unix_s = 1'700'000'000ULL;
const GatewayId A{"A"}, B{"B"};

void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

TickU uart_ticks(std::size_t size) {
    return static_cast<TickU>(((size + 3) * 10 * SECOND + 38399) / 38400);
}

TickU air_ticks(std::size_t size) {
    return static_cast<TickU>((size * 8 * SECOND + 2399) / 2400);
}

TickU wire_one_way(std::size_t size, unsigned factor) {
    return factor * (uart_ticks(size) + air_ticks(size));
}

TickU probe_width(unsigned factor) { return 26 * factor + 4; }
TickU control_width(unsigned factor) { return 26 * factor + 3 * storage_ticks; }

bool time_window_valid(const Time& clk, std::uint64_t issued_s, std::uint64_t expires_s) {
    return clk.estimate >= clk.error &&
           clk.estimate - clk.error >= issued_s &&
           clk.estimate + clk.error < expires_s;
}

struct Event {
    TickU at = 0;
    char kind = 0;
    unsigned node = 0;
    TickU id = 0;
    TickU life = 0;
    unsigned loss = 0;
};

struct Job {
    Event ev;
    TickU eligible = 0;
    unsigned attempts = 0;
    unsigned effects = 0;
    bool control() const { return ev.kind == 'C'; }
    TickU deadline() const { return ev.at + ev.life; }
    CommandId key() const { return CommandId{ev.id}; }
};

struct Flight {
    Job job;
    TickU middle = 0;
    TickU end = 0;
    Notice grant;
    std::string wire;
    bool reply = false;
    bool interrupted = false;
};

struct Node {
    NodeId name;
    unsigned items = 5;
    Router router;
    Config ctrl_cfg;
    Job* executing = nullptr;
    Dispatcher controls;
    NodeClock clock;
    sample::Endpoint sender, receiver;
    unsigned requests = 0, replies = 0;
    std::uint64_t last_sample_id = 0;
    std::string last_sample_wire;
    bool stale_checked = false;

    static Config make_cfg(const NodeId& id) {
        std::array<unsigned char, 32> root{};
        for (std::size_t i = 0; i < root.size(); ++i) root[i] = static_cast<unsigned char>(i + 1);
        return {3, 4, 5, id, root, {Session{1}, Sequence{0}}, {Session{2}, Sequence{0}}};
    }

    static sample::Provision make_prov(const NodeId& id) {
        std::array<unsigned char, 32> root{};
        for (std::size_t i = 0; i < root.size(); ++i) root[i] = static_cast<unsigned char>(i + 17);
        return {3, 4, 5, id, root, Session{7}, Sequence{0}, 0};
    }

    Node(unsigned index, unsigned item_count)
        : name{"n" + std::to_string(index + 100).substr(1)},
          items(item_count),
          router(name, BootId{1}, Tick{0}, RoutingConfig{5, probe_ttl, 2}),
          ctrl_cfg(make_cfg(name)),
          controls(ctrl_cfg, 64,
                   [this](const Command& c) {
                       check(executing && executing->key() == c.key.number &&
                                 ++executing->effects == 1,
                             "wrong or repeated execution");
                   }),
          clock(ctrl_cfg),
          sender(make_prov(name), sample::Role::node),
          receiver(make_prov(name), sample::Role::receiver) {
        check(sender.negotiate(receiver.offer()) == sample::Result::ok &&
                  receiver.negotiate(sender.offer()) == sample::Result::ok,
              "sample negotiation");
        check(router.advance(Tick{0}, BootId{1}, {{A, 0, -50}, {B, 0, -70}}).status == Status::ok,
              "initial route discovery");
    }

    void advance(TickU t, std::optional<unsigned> mask = {}) {
        Tick now{origin + t};
        if (!mask && router.now() == now) return;
        std::vector<Probe> probes;
        if (mask) {
            probes.push_back({A, t + 1, (*mask & 1u) ? std::optional<int>(-50) : std::nullopt});
            probes.push_back({B, t + 1, (*mask & 2u) ? std::optional<int>(-70) : std::nullopt});
        }
        check(router.advance(now, BootId{1}, probes).status == Status::ok, "router advance");
        const auto& p = router.state();
        const bool a = router.admit(A, p) == Admission::allow;
        const bool b = router.admit(B, p) == Admission::allow;
        check(unsigned(a) + unsigned(b) == unsigned(p.gateway.has_value()), "ambiguous grant");
    }

    Command command(const Job& j) const {
        return {{name, j.key()}, "sample", WireTime{j.ev.at + origin},
                WireTime{j.deadline() + origin}};
    }

    sample::Batch batch(const Job& j) const {
        sample::Batch b{j.ev.id, std::uint64_t(j.ev.at) * 25, 0,
                        {{1, -125, -2, 1, 0},
                         {2, 6500, -2, 2, 0},
                         {3, 800, 0, 3, 0},
                         {4, 3300, -3, 4, 0},
                         {5, 1, 0, 5, 0}}};
        b.items.resize(items);
        return b;
    }
};

struct Replay {
    unsigned nodes = 0, factor = 1;
    TickU until = 0, now = 0, busy_until = 0;
    std::string layout;
    unsigned links = 1, physical = 3, streak = 0;
    std::size_t peak_waiting = 0, max_wire = 0;
    unsigned stale_rejected = 0;
    std::vector<std::unique_ptr<Node>> net;
    std::deque<Event> pending_syncs;
    std::deque<Event> pending_probes;
    std::vector<Job> waiting;
    std::optional<Flight> flight;

    void report(const Job& j, const char* status) {
        if (j.control()) check(net[j.ev.node]->controls.remove(j.key()), "missing control tx");
        std::cout << "R " << j.ev.node << ' ' << j.ev.kind << ' ' << j.ev.id << ' ' << status
                  << ' ' << now << ' ' << j.effects << '\n';
    }

    void run_sync(const Event& ev) {
        auto& n = *net[ev.node];
        n.advance(now);
        const auto& grant = n.router.state();
        check(grant.gateway.has_value(), "TS1 sync without active grant");
        const std::uint64_t mono_s = (origin + now) / SECOND;
        const Time t1_time{base_unix_s + mono_s, 1};
        auto pkt = issue_time_sync(n.ctrl_cfg, grant, ev.id, t1_time);
        check(pkt && pkt->size() == 71, "TS1 issue failed");
        const TickU width = wire_one_way(pkt->size(), factor);
        max_wire = std::max(max_wire, pkt->size());
        const unsigned gw = grant.gateway->value == "A" ? 1u : 2u;
        if (physical & gw) {
            const auto res = n.clock.apply(n.router, *grant.gateway, *pkt, mono_s);
            check(res == TimeSyncResult::ok, "TS1 apply failed");
        }
        std::cout << "T " << now << ' ' << ev.node << ' ' << width << ' ' << pkt->size() << '\n';
        busy_until = now + width;
    }

    void start() {
        if (flight || now < busy_until) return;

        // 1. Authenticated TS1 time sync takes top priority when a route is active.
        if (links && !pending_syncs.empty()) {
            const auto ev = pending_syncs.front();
            if (now + wire_one_way(71, factor) <= until) {
                pending_syncs.pop_front();
                run_sync(ev);
                return;
            }
            pending_syncs.pop_front();
        }

        auto ctrl = waiting.end(), samp = waiting.end();
        if (links) {
            for (auto it = waiting.begin(); it != waiting.end(); ++it) {
                if (it->eligible > now) continue;
                auto& dst = it->control() ? ctrl : samp;
                if (dst == waiting.end() || it->ev.at < dst->ev.at) dst = it;
            }
        }

        // 2. Control priority (up to burst=2), then ultra-low-frequency probes, then samples.
        const bool prefer_ctrl =
            ctrl != waiting.end() && (streak < 2 || (pending_probes.empty() && samp == waiting.end()));
        if (!prefer_ctrl && !pending_probes.empty()) {
            const auto pw = probe_width(factor);
            const auto ev = pending_probes.front();
            pending_probes.pop_front();
            if (now + pw <= until) {
                streak = 0;
                std::cout << "H " << now << ' ' << ev.node << ' ' << pw << '\n';
                busy_until = now + pw;
                return;
            }
        }

        auto next = prefer_ctrl ? ctrl : (samp != waiting.end() ? samp : ctrl);
        if (next == waiting.end()) return;

        Job job = *next;
        waiting.erase(next);
        auto& n = *net[job.ev.node];
        n.advance(now);
        const auto& grant = n.router.state();
        check(grant.gateway.has_value(), "send without active route");

        std::string wire;
        TickU steps = 0;
        std::size_t wire_size = 0;
        if (job.control()) {
            streak = std::min(2u, streak + 1);
            auto packet = n.controls.poll(job.key(), n.router, Sequence{n.requests++});
            check(packet && !packet->over_budget, "control poll");
            wire = std::move(packet->bytes);
            wire_size = wire.size() + experiment::proof_size; // D2 (68B) + H1 (16B) = 84B
            steps = control_width(factor);
        } else {
            streak = 0;
            check(n.sender.seal(n.batch(job), grant, wire) == sample::Result::ok, "sample seal");
            wire_size = wire.size();
            steps = wire_one_way(wire_size, factor);
        }
        ++job.attempts;
        max_wire = std::max(max_wire, wire_size);
        const unsigned gw = grant.gateway->value == "A" ? 1u : 2u;
        std::cout << "S " << job.ev.node << ' ' << job.ev.kind << ' ' << job.ev.id << ' ' << now
                  << ' ' << steps << ' ' << gw << ' ' << wire_size << '\n';
        const TickU middle = now + (job.control() ? (26 * factor) / 2 + 2 * storage_ticks : steps / 2);
        flight = Flight{job, middle, now + steps, grant, std::move(wire), false, false};
        if (!(physical & gw)) flight->interrupted = true;
    }

    void midpoint(Flight& f, Node& n) {
        n.advance(now);
        const std::uint64_t mono_s = (origin + now) / SECOND;
        auto clk = n.clock.now(mono_s);
        check(clk.has_value(), "control execution blocked: NodeClock unsynchronized");
        const std::uint64_t t0_s = base_unix_s + (origin + f.job.ev.at) / SECOND;
        check(time_window_valid(*clk, t0_s - 2, t0_s + 10), "control outside TS1 clock window");

        n.executing = &f.job;
        auto d = n.controls.receive(n.router, *f.grant.gateway, v1::Kind::request, f.wire);
        n.executing = nullptr;
        if (!d.executed) {
            check(d.action == "path" || d.action == "auth" || d.action == "expired_request",
                  "unexpected control rejection");
            return;
        }
        check(n.router.admit(*f.grant.gateway, f.grant) == Admission::allow, "stale request");
        v1::Frame ack{Session{2}, Sequence{n.replies++}, Attempt{std::uint16_t(f.job.attempts)},
                      n.command(f.job), d.executed};
        auto p = n.controls.seal(ack, f.grant);
        check(p && p->bytes.size() == 68, "receipt size");
        f.wire = std::move(p->bytes);
        f.reply = true;
    }

    void service() {
        if (!flight) return;
        auto& f = *flight;
        auto& n = *net[f.job.ev.node];
        const unsigned gw = f.grant.gateway->value == "A" ? 1u : 2u;
        if (!links || !(physical & gw)) f.interrupted = true;
        if (now == f.middle && f.job.control() && !f.interrupted) midpoint(f, n);
        if (now != f.end) return;

        n.advance(now);
        Job job = f.job;
        bool ok = false;
        if (!f.interrupted && job.attempts > job.ev.loss) {
            if (job.control() && f.reply) {
                auto d = n.controls.receive(n.router, *f.grant.gateway, v1::Kind::receipt, f.wire);
                ok = d.action == "confirmed";
                if (ok) check(n.controls.outcome(job.key()) == Outcome::confirmed, "wrong ACK");
            } else if (!job.control()) {
                sample::Batch out;
                const auto res = n.receiver.receive(n.router, *f.grant.gateway, f.wire, out);
                ok = res == sample::Result::ok;
                check(ok ? (out == n.batch(job) && job.ev.id > n.last_sample_id)
                         : res == sample::Result::path,
                      "sample verify/monotonic");
                if (ok) {
                    // Explicit duplicate/stale sample rollback guard check (latest-valid-wins).
                    if (!n.stale_checked && !n.last_sample_wire.empty()) {
                        sample::Batch stale_out;
                        const auto rej =
                            n.receiver.receive(n.router, *f.grant.gateway, n.last_sample_wire, stale_out);
                        check(rej != sample::Result::ok, "stale sample must be rejected");
                        ++stale_rejected;
                        n.stale_checked = true;
                    }
                    n.last_sample_id = job.ev.id;
                    n.last_sample_wire = f.wire;
                }
            }
        }
        flight.reset();
        if (ok) {
            report(job, "delivered");
        } else if (!job.control()) {
            // Q-V1.2 lightweight telemetry: single-frame only, zero retries, zero S1 queue.
            report(job, "lost");
        } else if (job.attempts == 2 || now >= job.deadline()) {
            report(job, "unknown");
        } else {
            job.eligible = now + 1;
            waiting.push_back(job);
        }
    }

    void run() {
        check(bool(std::cin >> nodes >> until >> factor >> layout) &&
                  nodes >= 1 && nodes <= 19 && (factor == 1 || factor == 2) &&
                  layout.size() == nodes &&
                  layout.find_first_not_of("12345") == std::string::npos,
              "bad qv12 header");
        for (unsigned i = 0; i < nodes; ++i)
            net.emplace_back(std::make_unique<Node>(i, static_cast<unsigned>(layout[i] - '0')));

        Event ev{};
        auto read = [&]() {
            if (!(std::cin >> ev.at >> ev.kind >> ev.node >> ev.id >> ev.life >> ev.loss)) {
                check(std::cin.eof(), "malformed event");
                ev.at = until + 1;
            } else {
                check(ev.at >= now && ev.at < until, "unsorted event");
            }
        };
        read();

        TickU expiry[2] = {probe_ttl - origin, probe_ttl - origin};
        while (now <= until) {
            while (ev.at == now && (ev.kind == 'F' || ev.kind == 'P' || ev.kind == 'B')) {
                if (ev.kind == 'F') {
                    check(ev.id <= 3, "bad physical mask");
                    physical = ev.id;
                } else if (ev.kind == 'P') {
                    check(ev.id <= 3, "bad probe mask");
                    for (auto& n : net) n->advance(now, ev.id);
                    for (unsigned i = 0; i < 2; ++i) {
                        if (ev.id & (1u << i)) expiry[i] = now + probe_ttl;
                        else if (now >= expiry[i]) expiry[i] = until + 1;
                    }
                    const auto& active = net.front()->router.state().gateway;
                    links = !active ? 0u : (active->value == "A" ? 1u : 2u);
                } else if (ev.kind == 'B') {
                    busy_until = std::max(busy_until, ev.id);
                }
                read();
            }

            if (now >= expiry[0] || now >= expiry[1]) {
                for (auto& n : net) n->advance(now);
                for (unsigned i = 0; i < 2; ++i)
                    if (now >= expiry[i]) expiry[i] = until + 1;
                const auto& active = net.front()->router.state().gateway;
                links = !active ? 0u : (active->value == "A" ? 1u : 2u);
            }

            service();

            for (auto it = waiting.begin(); it != waiting.end();) {
                if (now >= it->deadline()) {
                    report(*it, it->control() ? (it->attempts ? "unknown" : "expired") : "lost");
                    it = waiting.erase(it);
                } else if (!links && !it->control()) {
                    report(*it, "offline");
                    it = waiting.erase(it);
                } else {
                    ++it;
                }
            }

            while (ev.at == now) {
                if (ev.kind == 'T') {
                    pending_syncs.push_back(ev);
                } else if (ev.kind == 'H') {
                    pending_probes.push_back(ev);
                } else if (ev.kind == 'C') {
                    Job job{ev, now};
                    check(net[ev.node]->controls.add(net[ev.node]->command(job),
                                                     control_width(factor), Retry{1, 1}) == Status::ok,
                          "control admission");
                    waiting.push_back(job);
                } else if (ev.kind == 'S') {
                    Job job{ev, now};
                    if (!links) {
                        report(job, "offline");
                    } else {
                        waiting.push_back(job);
                    }
                } else {
                    check(false, "unknown event kind");
                }
                peak_waiting = std::max(peak_waiting, waiting.size() + unsigned(flight.has_value()));
                read();
            }

            if (now == until) break;
            start();

            if (!flight && waiting.empty() && pending_syncs.empty() && pending_probes.empty()) {
                TickU next_t = std::min({ev.at, until, expiry[0], expiry[1]});
                if (busy_until > now && busy_until < next_t) next_t = busy_until;
                now = std::max(now + 1, next_t);
            } else {
                now += 1;
            }
        }

        if (flight) report(flight->job, "pending");
        for (const auto& j : waiting) report(j, "pending");
        std::cout << "X " << stale_rejected << '\n';
        std::cout << "M " << peak_waiting << ' ' << max_wire << '\n';
    }
};
} // namespace

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    Replay replay{};
    replay.run();
}
