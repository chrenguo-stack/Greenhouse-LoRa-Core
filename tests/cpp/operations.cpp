#include <greenhouse_lora/reports.hpp>
#include <greenhouse_lora/transactions.hpp>

#include <cstdlib>
#include <iostream>
#include <set>

using namespace greenhouse_lora;
#define CHECK(expr) do { if (!(expr)) { \
    std::cerr << __FILE__ << ':' << __LINE__ << ": " #expr << '\n'; \
    std::exit(EXIT_FAILURE); \
} } while (false)

const NodeId node{"n"};
const GatewayId A{"A"}, B{"B"};
const Notice online{node, BootId{1}, PathVersion{1}, A};
const Notice offline{node, BootId{1}, PathVersion{0}, {}};

void queue() {
    for (std::string name : {"short", "expired", "overflow", "flap"}) {
        const bool flap = name == "flap", overflow = name == "overflow";
        ReportQueue q(node, {flap ? 3u : 2u, flap ? 19u : overflow ? 30u :
                            name == "short" ? 20u : 10u, flap ? 5u : 0u});
        unsigned id = 0;
        for (unsigned t = 0; t <= 40; ++t) {
            const bool up = flap ? ((t >= 5 && t < 7) || t >= 20) : t >= 10;
            std::vector<Report> arrivals;
            if (t == 0 || ((flap || overflow) && t <= 2) || (!flap && t == 10))
                arrivals.push_back({id++, 1});
            auto batch = q.step(Tick{t}, up ? online : offline, arrivals);
            CHECK(batch.status == Status::ok);
            for (const auto& row : batch.finished)
                std::cout << name << ",n," << row.id << ',' << std::uint64_t(row.ready)
                          << ',' << row.saved << ',' << row.result << ',' << t << ','
                          << row.attempts << '\n';
        }
        CHECK(!q.size());
    }
}

void scheduling() {
    ReportQueue q(node, {4, 60});
    std::set<unsigned> ids;
    unsigned delivered = 0, full = 0;
    for (unsigned t = 0; t <= 624; ++t) {
        std::vector<Report> input;
        if (t < 600) input.push_back({t, 6});
        auto batch = q.step(Tick{t}, online, input);
        CHECK(batch.status == Status::ok && q.size() <= 4);
        for (const auto& row : batch.finished) {
            CHECK(ids.insert(row.id).second);
            delivered += row.result == "delivered";
            full += row.result == "full";
        }
        if (t == 600) CHECK(q.size() == 3 && delivered == 100 && full == 497);
    }
    CHECK(ids.size() == 600 && delivered == 103 && q.peak() == 4 && !q.size());
    ReportQueue busy(node, {1, 3});
    CHECK(!busy.step(Tick{0}, online, {{1, 1}}, true).started);
    CHECK(busy.step(Tick{3}, online).finished.at(0).result == "timeout");
    for (unsigned i = 0; i < 19; ++i) {
        ReportQueue paced(node, {2, 200, 6, i, 19});
        CHECK(!paced.step(Tick{0}, offline, {{1, 6}}).started);
        for (unsigned t = 1; t < 115; ++t) {
            auto row = paced.step(Tick{t}, online);
            CHECK(bool(row.started) == (t == (i ? i * 6 : 114)));
        }
    }
    Retry retry{3, 4, 127, 61};
    CHECK(retry.backoff(node, 7, 1) == 124 && retry.backoff(node, 7, 2) == 114);
    ReportQueue retrying(node, {1, 20}, Retry{1, 2});
    CHECK(retrying.step(Tick{0}, online, {{7, 3}}).started);
    CHECK(!retrying.step(Tick{1}, offline).started);
    CHECK(!retrying.step(Tick{3}, online).started);
    CHECK(!retrying.step(Tick{4}, online).started);
    CHECK(retrying.step(Tick{5}, online).started);
    auto failed = retrying.step(Tick{8}, online, {}, false, false);
    CHECK(failed.finished.at(0).result == "radio_failed" && failed.finished[0].attempts == 2);
}

Command command(unsigned number = 7) {
    return {{node, CommandId{number}}, "sample", WireTime{5}, WireTime{40}};
}

void recovery() {
    for (auto [cut, label] : std::vector<std::pair<Cut, std::string>>{
        {Cut::before_prepare_commit, "before_prepare_commit"}, {Cut::before_effect, "before_effect"},
        {Cut::after_effect, "after_effect"}, {Cut::before_result_commit, "before_result_commit"},
        {Cut::after_result_commit, "after_result_commit"}, {Cut::none, "ack_lost"}}) {
        MemoryJournal store(node, 4);
        unsigned effects = 0;
        auto effect = [&](const Command&) { ++effects; };
        {
            Executor first(store, effect);
            auto result = first.accept(command(), Tick{7}, cut);
            CHECK(result.action == (cut == Cut::none ? "execute" : "interrupted"));
        }
        Executor reboot(store, effect);
        auto before = reboot.query(command(), Tick{13});
        auto retry = reboot.accept(command(), Tick{14});
        Executor again(store, effect);
        auto second = again.accept(command(), Tick{16});
        std::cout << label << ',' << before.action << ',' << retry.action << ','
                  << second.action << ',' << effects << ',';
        if (second.executed) std::cout << std::uint32_t(*second.executed);
        std::cout << '\n';
    }
}

void ledger() {
    MemoryJournal store(node, 2);
    unsigned effects = 0;
    Executor run(store, [&](const Command&) { ++effects; });
    CHECK(run.accept(command(), Tick{4}).action == "expired_request");
    CHECK(run.accept(command(), Tick{5}).action == "execute");
    CHECK(run.accept(command(9), Tick{6}, Cut::before_effect).action == "interrupted");
    CHECK(run.accept(command(10), Tick{7}).action == "full");
    CHECK(run.accept(command(8), Tick{8}).action == "stale");
    auto changed = command();
    changed.payload = "changed";
    CHECK(run.accept(changed, Tick{9}).action == "conflict");
    CHECK(run.accept(command(), Tick{8}).action == "invalid");
    CHECK(run.accept(command(), Tick{39}).executed == WireTime{5});
    CHECK(run.accept(command(), Tick{40}).action == "expired_request");
    changed.expires = WireTime{50};
    CHECK(run.accept(changed, Tick{41}).action == "stale");
    changed.key.number = CommandId{10};
    CHECK(run.accept(changed, Tick{42}).action == "execute" && effects == 2);
}

std::string wire(const v1::Frame& f) {
    std::string raw;
    CHECK(v1::encode(f, raw) == v1::Result::ok);
    return raw;
}

void exchange() {
    Router r(node, BootId{1}, Tick{0});
    auto step = [&](unsigned t, std::vector<Probe> probes = {}) {
        CHECK(r.advance(Tick{t}, r.state().boot, probes).status == Status::ok);
    };
    step(0, {{A, 1, -50}, {B, 1, -70}});
    step(5);
    const auto old = r.state();
    MemoryJournal store(node, 4);
    unsigned effects = 0;
    Executor exec(store, [&](const Command&) { ++effects; });
    v1::ReceiveWindow requests(node, v1::Kind::request), acks(node, v1::Kind::receipt);
    CHECK(requests.register_session(Session{1}) == v1::Result::ok);
    CHECK(acks.register_session(Session{2}) == v1::Result::ok);
    Transaction tx(command(), 2, Retry{1, 1});
    auto first = tx.poll(Tick{5}, old, Session{1}, Sequence{1});
    CHECK(first && first->attempt == Attempt{1});
    step(6, {{A, 2, {}}});
    auto result = exec.receive(r, requests, A, old, wire(*first));
    CHECK(result.action == "execute" && result.executed == WireTime{6});
    CHECK(exec.receive(r, requests, A, old, wire(*first)).frame == v1::Result::duplicate);
    step(7, {{A, 3, {}}});
    CHECK(!tx.poll(Tick{7}, r.state(), Session{1}, Sequence{2}));
    step(8);
    auto second = tx.poll(Tick{8}, r.state(), Session{1}, Sequence{2});
    CHECK(second && second->attempt == Attempt{2});
    auto high = *second;
    high.sequence = Sequence{1000};
    CHECK(exec.receive(r, requests, A, old, wire(high)).frame == v1::Result::stale_path);
    CHECK(exec.receive(r, requests, A, old, wire(*second)).frame == v1::Result::stale_path);
    result = exec.receive(r, requests, B, r.state(), wire(*second));
    CHECK(result.action == "cached" && result.executed == WireTime{6} && effects == 1);
    v1::Frame ack{Session{2}, Sequence{1}, Attempt{1}, command(), result.executed};
    CHECK(!tx.ack(r, acks, B, r.state(), wire(ack)));
    ack.attempt = Attempt{2};
    ack.sequence = Sequence{2};
    CHECK(!tx.ack(r, acks, A, old, wire(ack)));
    step(10);
    CHECK(tx.ack(r, acks, B, r.state(), wire(ack)));
    CHECK(tx.outcome() == Outcome::confirmed && tx.executed() == WireTime{6});
    CHECK(!tx.ack(r, acks, B, r.state(), wire(ack)));

    Transaction lost(command(), 2), absent(command(), 2), expired(command(), 2);
    CHECK(lost.poll(Tick{5}, old, Session{1}, Sequence{1}));
    CHECK(!lost.poll(Tick{7}, old, Session{1}, Sequence{2}));
    CHECK(lost.outcome() == Outcome::unknown);
    CHECK(!absent.poll(Tick{5}, offline, Session{1}, Sequence{1}));
    CHECK(!absent.poll(Tick{7}, offline, Session{1}, Sequence{1}));
    CHECK(absent.outcome() == Outcome::not_sent);
    CHECK(!expired.poll(Tick{40}, old, Session{1}, Sequence{1}));
    CHECK(expired.outcome() == Outcome::expired);
}

void integration() {
    Router r(node, BootId{1}, Tick{0});
    auto advance = [&](unsigned time, std::vector<Probe> probes = {}) {
        CHECK(r.advance(Tick{time}, r.state().boot, probes).status == Status::ok);
    };
    advance(0, {{A, 1, -50}, {B, 1, -70}});
    advance(5);
    const auto old = r.state();
    ReportQueue q(node, {2, 15, 2});
    std::map<unsigned, unsigned> ends;
    std::map<unsigned, std::string> gateways;
    for (unsigned t = 5; t <= 13; ++t) {
        if (t == 6 || t == 7) advance(t, {{A, t, {}}, {B, t, {}}});
        else if (t == 10) advance(t, {{B, 10, -60}});
        else if (t != 5) advance(t);
        std::vector<Report> input;
        if (t == 5 || t == 7 || t == 10) input.push_back({t, 1});
        auto batch = q.step(Tick{t}, r.state(), input);
        CHECK(batch.status == Status::ok);
        if (batch.started) gateways[batch.started->id] = batch.started->path.gateway->value;
        for (auto row : batch.finished) {
            CHECK(row.result == "delivered" && ends.emplace(row.id, t).second);
        }
    }
    CHECK(q.peak() == 2 && !q.size());
    CHECK(ends[5] == 6 && ends[7] == 13 && ends[10] == 11);
    CHECK(gateways[5] == "A" && gateways[7] == "B" && gateways[10] == "B");

    const auto before = r.state();
    MemoryJournal journal(node, 2);
    unsigned effects = 0;
    auto effect = [&](const Command&) { ++effects; };
    v1::Frame f{Session{1}, Sequence{1}, Attempt{1}, command(), {}};
    {
        Executor run(journal, effect);
        v1::ReceiveWindow rx(node, v1::Kind::request);
        CHECK(rx.register_session(Session{1}) == v1::Result::ok);
        CHECK(run.receive(r, rx, B, before, wire(f), Cut::after_effect).action == "interrupted");
    }
    CHECK(r.restart(BootId{2}, Tick{14}) == Status::ok);
    advance(14, {{B, 1, -50}});
    advance(19);
    Executor reboot(journal, effect);
    v1::ReceiveWindow rx(node, v1::Kind::request);
    CHECK(rx.register_session(Session{1}) == v1::Result::ok);
    CHECK(reboot.receive(r, rx, B, before, wire(f)).frame == v1::Result::stale_path);
    CHECK(reboot.receive(r, rx, A, old, wire(f)).frame == v1::Result::stale_path);
    CHECK(reboot.receive(r, rx, B, r.state(), wire(f)).action == "unknown");
    CHECK(effects == 1);
}

void deadlines() {
    Router r(node, BootId{1}, Tick{0});
    CHECK(r.advance(Tick{0}, BootId{1}, {{A, 1, -50}}).status == Status::ok);
    CHECK(r.advance(Tick{5}, BootId{1}).status == Status::ok);
    v1::ReceiveWindow rx(node, v1::Kind::receipt);
    CHECK(rx.register_session(Session{2}) == v1::Result::ok);
    auto c = command();
    c.expires = WireTime{9};
    Transaction late(c, 2), expiry(c, 4);
    CHECK(late.poll(Tick{5}, r.state(), Session{1}, Sequence{1}));
    CHECK(expiry.poll(Tick{5}, r.state(), Session{1}, Sequence{2}));
    v1::Frame ack{Session{2}, Sequence{1}, Attempt{1}, c, WireTime{6}};
    CHECK(r.advance(Tick{8}, BootId{1}).status == Status::ok);
    CHECK(!late.ack(r, rx, A, r.state(), wire(ack)));
    CHECK(!late.poll(Tick{8}, r.state(), Session{1}, Sequence{3}));
    CHECK(late.outcome() == Outcome::unknown);
    ack.sequence = Sequence{2};
    ack.command.payload = "different";
    CHECK(!expiry.ack(r, rx, A, r.state(), wire(ack)));
    CHECK(r.advance(Tick{9}, BootId{1}).status == Status::ok);
    ack.sequence = Sequence{3};
    ack.command = c;
    CHECK(!expiry.ack(r, rx, A, r.state(), wire(ack)));
    CHECK(expiry.outcome() == Outcome::unknown);
    CHECK(!late.ack(r, rx, A, r.state(), wire(ack)));
}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    const std::string mode = argv[1];
    if (mode == "queue") queue();
    else if (mode == "recovery") recovery();
    else if (mode == "scheduling") scheduling();
    else if (mode == "ledger") ledger();
    else if (mode == "exchange") exchange();
    else if (mode == "integration") integration();
    else if (mode == "deadlines") deadlines();
    else return EXIT_FAILURE;
}
