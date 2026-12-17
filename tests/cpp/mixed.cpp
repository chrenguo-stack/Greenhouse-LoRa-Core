// DESIGN-05 host probe. Stream input and completed rows outside the bounded scheduler.
#include <greenhouse_lora/dispatch.hpp>
#include <greenhouse_lora/samples.hpp>
#include <algorithm>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <fstream>
#include <pthread.h>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>

using namespace greenhouse_lora;
using experiment::Dispatcher;
namespace {
using Time = std::uint32_t;
constexpr Time probe_ttl = 5000;
constexpr Time origin = 5; // Complete discovery before workload tick zero.
const GatewayId A{"A"}, B{"B"};
void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

struct Event {
    Time at;
    char kind;
    unsigned node, id, life, losses, sampled;
};

struct Job {
    Event event;
    Time eligible;
    unsigned attempts = 0, effects = 0;
    bool saved = false;
    bool control() const { return event.kind == 'C'; }
    Time deadline() const { return event.at + event.life; }
    CommandId key() const { return CommandId{event.id}; }
};

struct Flight {
    Job job;
    Time middle, end;
    Notice grant;
    std::string wire;
    bool reply = false, interrupted = false;
};

struct Node {
    NodeId name;
    Router router;
    Job* executing = nullptr;
    Dispatcher controls;
    sample::Endpoint sender, receiver;
    unsigned requests = 0, replies = 0;
    unsigned count[2]{}, peak[2]{};

    sample::Provision provision() const {
        return {3,4,5,name,{},Session{7},Sequence{0},0};
    }
    explicit Node(unsigned index, bool monitored)
        : name{"n" + std::to_string(index + 100).substr(1)},
          router(name, BootId{1}, Tick{0}, monitored ? RoutingConfig{5,probe_ttl,2} : RoutingConfig{5,100000000,1}),
          controls({3,4,5,name,{},{Session{1},Sequence{0}},{Session{2},Sequence{0}}},
                   64, [this](const Command& c) {
                       check(executing && executing->key() == c.key.number &&
                             ++executing->effects == 1, "wrong or repeated execution");
                   }),
          sender(provision(), sample::Role::node), receiver(provision(), sample::Role::receiver) {
        check(sender.negotiate(receiver.offer()) == sample::Result::ok &&
              receiver.negotiate(sender.offer()) == sample::Result::ok, "negotiation");
        check(router.advance(Tick{0}, BootId{1}, {{A,0,-50},{B,0,-70}}).status == Status::ok,
              "discovery");
    }
    void advance(Time t, std::optional<unsigned> links = {}, bool only_a = false) {
        Tick now{origin+t};
        if (!links && router.now() == now) return;
        std::vector<Probe> probes;
        if (links) {
            probes.push_back({A, t+1, *links & 1 ? std::optional<int>(-50) : std::nullopt});
            if (!only_a) probes.push_back({B, t+1, *links & 2 ? std::optional<int>(-70) : std::nullopt});
        }
        check(router.advance(now, BootId{1}, probes).status == Status::ok, "route clock");
        const auto& p = router.state();
        const bool a = router.admit(A,p) == Admission::allow;
        const bool b = router.admit(B,p) == Admission::allow;
        check(unsigned(a)+unsigned(b) == unsigned(p.gateway.has_value()), "ambiguous grant");
    }
    Command command(const Job& job) const {
        return {{name,job.key()}, "sample", WireTime{job.event.at+origin},
                WireTime{job.deadline()+origin}};
    }
};

sample::Batch batch(const Job& job, std::string_view layout) {
    sample::Batch result{job.event.id, std::uint64_t(job.event.sampled)*25, 0,
            {{1,-125,-2,1,0},{2,0,-2,2,1},{3,800,0,3,0},{4,3300,-3,4,0},{5,1,0,5,0}}};
    if (!layout.empty()) {
        auto count = layout[job.event.node]-'0';
        check(count > 0, "sample on control-only node");
        result.items.resize(count);
        // A valid second metric, distinct from the historical missing reading.
        if (count > 1) result.items[1] = {2,6500,-2,2,0};
    }
    return result;
}

struct Replay {
    std::string_view layout;
    unsigned nodes, until, capacity, slot, timed, burst;
    unsigned probes_left = 0, probe_node = 0;
    Time probe_due = 0;
    std::optional<Time> last_saved_slot;
    unsigned streak = 0, links = 3, physical = 3, peak_total = 0, max_wire = 0;
    Time now = 0, busy_until = 0;
    std::vector<std::unique_ptr<Node>> network;
    std::vector<Job> waiting;
    std::optional<Flight> flight;

    // Modes 8/9 add one tick per commit, 10/11 and 12/13 add two.
    unsigned storage() const { return timed < 8 ? 0 : timed < 10 ? 1 : 2; }

    bool first_service = false;

    unsigned wake() const {
        // One downlink preamble per attempt, never shared between target addresses.
        return timed >= 20 ? 20 : timed < 14 ? 0 : 20u << ((timed-14)/2);
    }

    // 18 B receipt: one UART tick, three air ticks and 100 ms turnaround.
    unsigned receipt() const { return timed >= 24 ? 4*(1+timed%2)+4 : 0; }

    unsigned duration(bool control) const {
        if (timed == 23) return (control ? 26 : 19) * 2; // 57600
        if (timed >= 12) return (control ? 26 : 20) * (1 + timed % 2) + (control ? 0 : receipt()); // 38400
        // Modes 4/5: H1 at 9600, 6/7: H1 at 19200. Odd modes double occupancy.
        if (timed >= 4) {
            unsigned steps = timed < 6 ? (control ? 32 : 24) : (control ? 28 : 21);
            return steps * (1 + timed % 2);
        }
        if (timed >= 2) return (control ? 26 : 24) * (timed - 1);
        return timed ? (control ? 10 : 8) : (control ? 4 : 6);
    }

    void report(const Job& job, const char* status, bool admitted = true) {
        auto& n = *network[job.event.node];
        const bool k = job.control();
        if (admitted) {
            check(n.count[k] > 0, "occupancy underflow");
            --n.count[k];
            if (k) check(n.controls.remove(job.key()), "missing transaction");
        }
        std::cout << "R " << job.event.node << ' ' << job.event.kind << ' ' << job.event.id
                  << ' ' << status << ' ' << now << ' ' << job.saved << ' ' << job.effects
                  << ' ' << n.peak[k] << '\n';
    }

    void arrive(Event e) {
        check(e.node < nodes && (e.kind == 'C' || e.kind == 'S') &&
              e.sampled <= e.at && e.life && e.life <= 1000000 && e.at < until, "invalid workload");
        auto& n = *network[e.node];
        Job job{e,now};
        const bool k = job.control();
        if (n.count[k] == (k ? 2 : capacity)) {
            auto victim = std::find_if(waiting.begin(), waiting.end(), [&](const Job& w) {
                return !k && w.saved && w.event.node == e.node;
            });
            if (victim == waiting.end()) return report(job, "full", false);
            report(*victim,"replaced");
            waiting.erase(victim);
        }
        if (k) {
            check(n.controls.add(n.command(job), duration(true)+wake()+3*storage(), Retry{1,1}) == Status::ok,
                  "control admission");
        } else {
            job.saved = !links;
            job.eligible += storage(); // S1 enqueue runs locally even while offline.
        }
        waiting.push_back(job);
        ++n.count[k];
        n.peak[k] = std::max(n.peak[k], n.count[k]);
        auto total = unsigned(waiting.size()) + unsigned(flight.has_value());
        check(total <= nodes*(capacity+2), "unbounded backlog");
        peak_total = std::max(peak_total, total);
    }

    void start() {
        if (flight || now < busy_until || (waiting.empty() && !probes_left)) return;
        if (!links && !(timed >= 24 && probes_left)) return;
        auto control = waiting.end(), live = waiting.end(), saved = waiting.end();
        for (auto it = waiting.begin(); it != waiting.end(); ++it) {
            if (it->eligible > now) continue;
            if (it->saved && slot) {
                if (now/slot % nodes != it->event.node) continue;
                // One start per rotating window. A late finish blocks the next
                // owner until this non-preemptive flight has actually finished.
                if (timed >= 24 ? last_saved_slot == now/slot : now%slot != 0) continue;
            }
            auto& target = it->control() ? control : it->saved ? saved : live;
            if (target == waiting.end() || it->event.at < target->event.at) target = it;
        }
        // Preserve the one-tick retry backoff. Yield only if the retry and
        // the entire check can still finish inside this node's six seconds.
        bool due = control == waiting.end() && live == waiting.end();
        if (timed >= 24 && probes_left) {
            const auto needed = duration(true)+wake()+3*storage() + duration(true)+4;
            auto retry = std::find_if(waiting.begin(),waiting.end(),[&](const Job& j) {
                return links && j.control() && j.attempts &&
                       std::max(now,j.eligible)+needed <= probe_due+6*40;
            });
            // A live/saved sample can be owed a turn after a control burst.
            // Its worst-case service is shorter than the reserved retry.
            due = retry == waiting.end();
            if (!due) {
                if (now < retry->eligible) return;
                control = retry;
            }
        }
        if (probes_left && due) {
            const unsigned width = duration(true)+4; // 84 B each way + 100 ms
            std::cout << "H " << now << ' ' << (timed >= 24 ? probe_node : nodes-probes_left) << ' ' << width << '\n';
            --probes_left;
            busy_until = now+width;
            return;
        }
        auto sample_job = live == waiting.end() ? saved : live;
        auto next = control != waiting.end() && (sample_job == waiting.end() || streak < burst)
                    ? control : sample_job;
        // One tie on a direct handover. Protect every queued control's
        // first reply budget, including time still needed for S1 admission.
        if (first_service && control != waiting.end() && next == control) {
            auto tied = std::find_if(waiting.begin(),waiting.end(),[&](const Job& j) {
                return !j.control() && !j.saved && !j.attempts &&
                       j.event.at == control->event.at && now <= j.eligible;
            });
            if (tied != waiting.end() && (live == waiting.end() || live == tied)) {
                auto end = tied->eligible + duration(false) + 2*storage();
                bool fits = true;
                for (const auto& j : waiting) if (j.control()) {
                    end += duration(true) + wake() + 3*storage();
                    if (end >= j.deadline()) fits = false;
                }
                if (fits && now < tied->eligible) return;
                if (fits) next = tied;
            }
        }
        if (next == waiting.end()) return;
        first_service = false;
        Job job = *next;
        if (timed >= 24 && job.saved && slot) last_saved_slot = now/slot;
        waiting.erase(next);
        auto& n = *network[job.event.node];
        n.advance(now);
        const auto& grant = n.router.state();
        check(grant.gateway.has_value(), "send without grant");
        std::string wire;
        if (job.control()) {
            streak = std::min(burst,streak+1);
            auto packet = n.controls.poll(job.key(), n.router, Sequence{n.requests++});
            check(packet && !packet->over_budget, "control poll");
            wire = std::move(packet->bytes);
        } else {
            streak = 0;
            check(n.sender.seal(batch(job,layout),grant,wire) == sample::Result::ok, "sample seal");
        }
        ++job.attempts;
        auto steps = duration(job.control());
        if (!layout.empty() && !job.control()) {
            auto bytes = unsigned(wire.size());
            auto uart = ((bytes+3)*10*40+38399)/38400;
            auto air = (bytes*8*40+2399)/2400;
            steps = (1+timed%2)*(uart+air) + receipt();
        }
        auto middle = now + steps/2;
        if (job.control()) {
            // First execution has a durable clock and prepare before the effect,
            // then a result. A cached retry commits only the clock.
            // Reserve a full first execution on retry if the first request may
            // have been physically lost. Do not shorten the slot on a cache hit.
            const bool full = job.attempts == 1 || wake();
            middle += wake() + (full ? 2 : 1) * storage();
            steps += wake() + (full ? 3 : 1) * storage();
        } else if (job.attempts > job.event.losses) {
            steps += 2*storage(); // S1 receive followed by sender confirmation.
        } else if (receipt()) {
            steps += storage(); // Wait for the peer write even on timeout.
        }
        // D2 stays intact in the trusted replay. Charge the actual forwarded length.
        auto wire_size = unsigned(wire.size());
        if (timed >= 4 && job.control()) wire_size += experiment::proof_size;
        max_wire = std::max(max_wire,wire_size);
        std::cout << "S " << job.event.node << ' ' << job.event.kind << ' ' << job.event.id
                  << ' ' << now << ' ' << steps << ' ' << (grant.gateway->value=="A" ? 1 : 2)
                  << ' ' << job.saved << ' ' << wire_size << '\n';
        flight = Flight{job,middle,now+steps,grant,std::move(wire)};
        if (wake() && !(physical & links)) flight->interrupted = true;
    }

    void midpoint(Flight& f, Node& n) {
        n.advance(now);
        n.executing = &f.job;
        auto d = n.controls.receive(n.router,*f.grant.gateway,v1::Kind::request,f.wire);
        n.executing = nullptr;
        if (!d.executed) {
            check(d.action == "path" || d.action == "auth" || d.action == "expired_request",
                  "unexpected request rejection");
            return;
        }
        check(n.router.admit(*f.grant.gateway,f.grant) == Admission::allow, "stale request");
        v1::Frame ack{Session{2},Sequence{n.replies++},Attempt{std::uint16_t(f.job.attempts)},
                      n.command(f.job),d.executed};
        auto p = n.controls.seal(ack,f.grant);
        check(p && p->bytes.size() == 68, "receipt size");
        f.wire = std::move(p->bytes);
        f.reply = true;
    }

    void service() {
        if (!flight) return;
        auto& f = *flight;
        auto& n = *network[f.job.event.node];
        const auto gateway = f.grant.gateway->value == "A" ? 1u : 2u;
        if (!links || !(physical & gateway)) f.interrupted = true;
        if (now == f.middle && f.job.control() && !(wake() && f.interrupted)) midpoint(f,n);
        if (now != f.end) return;
        n.advance(now);
        auto job = f.job;
        bool ok = false;
        if (job.attempts > job.event.losses && !(wake() && f.interrupted)) {
            if (job.control() && f.reply) {
                auto d = n.controls.receive(n.router,*f.grant.gateway,v1::Kind::receipt,f.wire);
                ok = d.action == "confirmed";
                if (ok) check(n.controls.outcome(job.key()) == Outcome::confirmed, "wrong ACK");
            } else if (!job.control()) {
                sample::Batch out;
                auto result = n.receiver.receive(n.router,*f.grant.gateway,f.wire,out);
                ok = result == sample::Result::ok;
                check(ok ? out == batch(job,layout) : result == sample::Result::path, "sample mismatch");
            }
        }
        if (ok) check(n.router.admit(*f.grant.gateway,f.grant) == Admission::allow, "stale delivery");
        const bool interrupted = f.interrupted;
        flight.reset();
        if (ok) report(job,"delivered");
        else if (job.attempts == (job.control() ? 2u : 3u) || now >= job.deadline())
            report(job,job.control() ? "unknown" : "failed");
        else {
            if (interrupted && !job.control() && (!wake() || !links)) job.saved = true;
            // A sample can wait for another observation without blocking control.
            job.eligible = now + (wake() && !job.control() ? 60 : 1);
            waiting.push_back(job);
        }
    }

    void run() {
        check(bool(std::cin >> nodes >> until >> capacity >> slot >> timed >> burst) &&
              nodes && nodes <= 19 && capacity && capacity <= 16 && until <= 3*24*60*60*40 &&
              (timed <= 21 || (timed >= 23 && timed <= 25)) && burst && burst <= 16, "bad experiment bounds");
        if (!layout.empty())
            check((timed == 15 || timed >= 24) && layout.size() == nodes &&
                  layout.find_first_not_of("012345") == std::string_view::npos, "bad layout");
        for (unsigned i=0; i<nodes; ++i) network.emplace_back(std::make_unique<Node>(i,wake() != 0));
        waiting.reserve(nodes*(capacity+2));
        Event e{};
        auto read = [&]() {
            if (!(std::cin >> e.at >> e.kind >> e.node >> e.id >> e.life >> e.losses >> e.sampled)) {
                check(std::cin.eof(), "malformed input");
                e.at = until+1;
            } else check(e.at >= now && e.at < until, "unsorted event");
        };
        read();
        Time expiry[2] = {probe_ttl-origin, probe_ttl-origin};
        while (now <= until) {
            if (e.at == now && e.kind == 'F') {
                check(wake() && e.id <= 3, "physical mask");
                physical = e.id; // Ground truth affects transmission only.
                read();
            }
            const bool only_a = e.at == now && e.kind == 'A';
            if (only_a) check(timed >= 20 && nodes == 1 && e.id <= 1, "isolated A probe");
            const bool probe = only_a || (e.at == now && e.kind == 'P');
            if (probe || (wake() && (now >= expiry[0] || now >= expiry[1]))) {
                for (auto& n : network) n->advance(now,probe ? std::optional<unsigned>{e.id} : std::nullopt,only_a);
                const auto previous = links;
                if (probe) links = e.id;
                for (unsigned i=0; i<2; ++i) {
                    if (probe && (e.id & (1u << i))) expiry[i] = now + probe_ttl;
                    else if (now >= expiry[i]) expiry[i] = until+1;
                }
                if (wake()) {
                    const auto& active = network.front()->router.state().gateway;
                    links = !active ? 0 : active->value == "A" ? 1 : 2;
                    if (timed >= 20 && previous != links)
                        first_service = previous && links;
                    std::cout << "G " << now << ' ' << links << '\n';
                }
                if (probe) read();
            }
            if (e.at == now && e.kind == 'B') {
                busy_until = e.id;
                read();
            }
            if (e.at == now && e.kind == 'H') {
                check(nodes == 8 && !probes_left && e.id < nodes &&
                      ((timed == 15 && now >= busy_until) || timed >= 24), "invalid probe round");
                probe_due = now;
                probe_node = e.id;
                probes_left = timed >= 24 ? 1 : nodes;
                read();
            }
            service();
            for (auto it=waiting.begin(); it!=waiting.end();) {
                if (now >= it->deadline()) {
                    report(*it,it->control() && it->attempts ? "unknown" : "expired");
                    it = waiting.erase(it);
                } else {
                    if (!links && !it->control()) it->saved = true;
                    ++it;
                }
            }
            while (e.at == now) {
                arrive(e);
                read();
            }
            if (now == until) break;
            start();
            now = !flight && waiting.empty() && !probes_left ? std::min(e.at,until) : now+1;
            if (wake()) now = std::min({now,expiry[0],expiry[1]});
        }
        if (flight) report(flight->job,"pending");
        for (auto& job : waiting) report(job,"pending");
        for (auto& n : network) check(!n->count[0] && !n->count[1], "unaccounted occupancy");
        // Linux VmHWM starts at exec, unlike the inherited ru_maxrss.
        std::ifstream proc("/proc/self/status");
        std::string label;
        unsigned rss = 0;
        while (proc >> label) {
            if (label == "VmHWM:") { proc >> rss; break; }
            std::getline(proc,label);
        }
        std::cout << "M " << peak_total << ' ' << max_wire << ' ' << sizeof(Node) << ' '
                  << sizeof(Job) << ' ' << sizeof(Flight) << ' ' << waiting.capacity()
                  << ' ' << rss << '\n';
    }
};

// Optional Linux/x86-64 probe: measure touched stack after a joined worker.
// Run separately from sanitizers. The guard page is outside the usable range.
void measure() {
    constexpr std::size_t size = 1024*1024;
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* base = static_cast<unsigned char*>(mmap(nullptr,size+page,PROT_READ|PROT_WRITE,
                                                 MAP_PRIVATE|MAP_ANONYMOUS,-1,0));
    check(base != MAP_FAILED && !mprotect(base,page,PROT_NONE), "stack mapping");
    auto* stack = base+page;
    std::fill_n(stack,size,0xa5);
    pthread_attr_t attr;
    pthread_t worker;
    check(!pthread_attr_init(&attr) && !pthread_attr_setstack(&attr,stack,size), "stack size");
    check(!pthread_create(&worker,&attr,[](void*) -> void* {
        Replay replay{};
        replay.run();
        return nullptr;
    },nullptr), "worker");
    check(!pthread_join(worker,nullptr) && !pthread_attr_destroy(&attr), "join");
    std::size_t untouched = 0;
    while (untouched < size && stack[untouched] == 0xa5) ++untouched;
    std::cerr << "stack bytes touched " << size-untouched << '\n';
    check(!munmap(base,size+page), "unmap");
}
} // namespace

int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    if (argc == 2 && std::string_view(argv[1]) == "measure") measure();
    else {
        Replay replay{};
        if (argc == 3 && std::string_view(argv[1]) == "items") replay.layout = argv[2];
        replay.run();
    }
}
