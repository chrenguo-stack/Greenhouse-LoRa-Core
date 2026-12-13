#include <greenhouse_lora/recovery.hpp>
#include <greenhouse_lora/dispatch.hpp>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <sys/wait.h>
#include <unistd.h>

using namespace greenhouse_lora;
using namespace greenhouse_lora::experiment;
namespace fs = std::filesystem;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

namespace {
const NodeId node{"n"};
const Scope scope{3, 4, node, 2};
const Command cmd{{node, CommandId{0}}, "sample", WireTime{5}, WireTime{20}};
Command numbered(unsigned n) {
    auto c = cmd;
    c.key.number = CommandId{n};
    return c;
}
struct Temp {
    char name[40] = "/tmp/n3l-recovery-XXXXXX";
    fs::path dir;
    Temp() {
        CHECK(mkdtemp(name));
        dir = fs::path(name) / "journal";
    }
    ~Temp() { fs::remove_all(name); }
};
template<class F> void rejected(F f) {
    try { f(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error("expected isolation");
}

void clock_cases() {
    Temp t;
    int actions = 0;
    auto effect = [&](const Command&) { ++actions; };
    {
        Recovery r(t.dir, scope, Open::install);
        CHECK(r.boot() == BootId{1});
        CHECK(r.accept(cmd, {}, effect).action == "clock");
        CHECK(r.accept(cmd, Time{0, 1}, effect).action == "clock");
        CHECK(r.accept(cmd, Time{UINT64_MAX, 1}, effect).action == "clock");
        CHECK(r.accept(cmd, Time{5, 1}, effect).action == "outside");
        CHECK(actions == 0);
        CHECK(r.accept(cmd, Time{6, 1}, effect).executed == WireTime{6});
        CHECK(r.accept(cmd, Time{7, 3}, effect).action == "clock");
        CHECK(r.accept(numbered(1), Time{18, 1}, effect).action == "execute");
        CHECK(r.accept(numbered(2), Time{19, 1}, effect).action == "outside");
    }
    Recovery r(t.dir, scope, Open::resume);
    CHECK(r.boot() == BootId{2});
    CHECK(r.accept(numbered(2), Time{18, 0}, effect).action == "clock");
    CHECK(r.accept(numbered(2), Time{19, 0}, effect).action == "clock");
    CHECK(r.accept(cmd, Time{20, 0}, effect).action == "outside");
    auto reused = cmd;
    reused.expires = WireTime{30};
    CHECK(r.accept(reused, Time{21, 0}, effect).action == "stale");
    CHECK(actions == 2);
    auto last = numbered(3);
    last.expires = WireTime{UINT32_MAX};
    CHECK(r.accept(last, Time{UINT32_MAX-1, 0}, effect).action == "execute");
    CHECK(r.accept(last, Time{UINT32_MAX, 0}, effect).action == "outside");
}

void counters() {
    Temp t;
    constexpr auto max = UINT32_MAX;
    {
        Recovery r(t.dir, scope, Open::install);
        CHECK(!r.reserve(Counter::command, 0));
        CHECK(r.reserve(Counter::command, max-1) == 0);
        CHECK(r.reserve(Counter::sequence, 7) == 0);
        CHECK(r.reserve(Counter::session, max-2) == 1);
        CHECK(r.next_path() == PathVersion{1});
    }
    {
        Recovery r(t.dir, scope, Open::resume);
        CHECK(r.reserve(Counter::sequence, max-8) == 7);
        for (auto k : {Counter::command, Counter::sequence, Counter::session}) {
            CHECK(!r.reserve(k, 3));
            CHECK(r.reserve(k, 1) == max-1);
            CHECK(r.reserve(k, 1) == max);
            CHECK(!r.reserve(k, 1));
        }
        CHECK(r.next_path() == PathVersion{1} && r.boot() == BootId{2});
    }
    Recovery r(t.dir, scope, Open::resume);
    for (auto k : {Counter::command, Counter::sequence, Counter::session})
        CHECK(!r.reserve(k, 1));
    CHECK(successor(UINT64_MAX-1) == UINT64_MAX && !successor(UINT64_MAX));
    auto long_lived = cmd;
    long_lived.expires = WireTime{UINT32_MAX};
    Transaction tx(long_lived, 1, Retry{65534});
    const Notice path{node, BootId{1}, PathVersion{1}, GatewayId{"A"}};
    for (unsigned i = 1; i <= UINT16_MAX; ++i) {
        auto frame = tx.poll(Tick{4+i}, path, Session{1}, Sequence{i});
        CHECK(frame && frame->attempt == Attempt{static_cast<std::uint16_t>(i)});
        CHECK(frame->command.expires == long_lived.expires);
    }
    CHECK(!tx.poll(Tick{65540}, path, Session{1}, Sequence{65536}));
    CHECK(tx.outcome() == Outcome::unknown);
    bool invalid = false;
    try { Transaction bad(cmd, 1, Retry{65535}); }
    catch (const std::invalid_argument&) { invalid = true; }
    CHECK(invalid);
}

void interruptions() {
    for (auto cut : {Cut::before_prepare_commit, Cut::before_effect, Cut::after_effect,
                     Cut::before_result_commit, Cut::after_result_commit, Cut::none}) {
        Temp t;
        auto trace = t.dir.parent_path() / "effects";
        auto effect = [&](const Command&) {
            std::ofstream file(trace, std::ios::app);
            file << 'x' << std::flush;
            CHECK(file.good());
        };
        auto child = fork();
        CHECK(child >= 0);
        if (!child) {
            Recovery r(t.dir, scope, Open::install);
            auto result = r.accept(cmd, Time{6, 0}, effect, [=](Cut stage) {
                if (stage == cut) _exit(42);
            });
            _exit(cut == Cut::none && result.action == "execute" ? 42 : 43);
        }
        int status = 0;
        CHECK(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 42);
        Recovery restored(t.dir, scope, Open::resume);
        auto result = restored.accept(cmd, Time{8, 0}, effect);
        if (cut == Cut::before_prepare_commit) CHECK(result.action == "execute");
        else if (cut == Cut::after_result_commit || cut == Cut::none)
            CHECK(result.action == "cached" && result.executed == WireTime{6});
        else CHECK(result.action == "unknown" && !result.executed);
        auto changed = cmd;
        changed.payload = "other";
        CHECK(restored.accept(changed, Time{9, 0}, effect).action == "conflict");
        if (cut == Cut::before_effect) CHECK(!fs::exists(trace));
        else CHECK(fs::file_size(trace) == 1);
    }
}

void storage() {
    Temp t;
    int effects = 0;
    auto effect = [&](const Command&) { ++effects; };
    rejected([&]{ Recovery missing(t.dir, scope, Open::resume); });
    auto old = t.dir.parent_path() / "old";
    {
        Recovery r(t.dir, scope, Open::install);
        rejected([&]{ Recovery busy(t.dir, scope, Open::resume); });
        fs::copy_file(t.dir / "state", old);
        CHECK(r.accept(cmd, Time{6, 0}, effect).action == "execute");
        CHECK(r.accept(numbered(1), Time{7, 0}, effect).action == "execute");
        CHECK(r.accept(numbered(2), Time{8, 0}, effect).action == "full");
        CHECK(effects == 2);
    }
    rejected([&]{ Recovery reset(t.dir, scope, Open::install); });
    auto wrong = scope;
    ++wrong.domain;
    rejected([&]{ Recovery mismatch(t.dir, wrong, Open::resume); });
    fs::copy_file(old, t.dir / "state", fs::copy_options::overwrite_existing);
    rejected([&]{ Recovery rollback(t.dir, scope, Open::resume); });
    for (auto name : {"state", "anchor"}) {
        Temp broken;
        { Recovery init(broken.dir, scope, Open::install); }
        fs::resize_file(broken.dir / name, 3);
        rejected([&]{ Recovery bad(broken.dir, scope, Open::resume); });
    }
    for (bool after : {false, true}) {
        Temp full;
        {
            Recovery r(full.dir, scope, Open::install);
            if (!after) r.write_limit(0);
            auto d = r.accept(cmd, Time{6, 0}, [&](const Command& c) {
                effect(c);
                r.write_limit(0);
            });
            CHECK(d.action == (after ? "unknown" : "storage_error"));
            CHECK(!r.reserve(Counter::session, 1));
            CHECK(r.accept(cmd, Time{7, 0}, effect).action == "storage_error");
        }
        Recovery r(full.dir, scope, Open::resume);
        CHECK(r.accept(cmd, Time{8, 0}, effect).action == (after ? "unknown" : "execute"));
    }
    CHECK(effects == 4);
    Temp partial;
    {
        Recovery r(partial.dir, scope, Open::install);
        r.write_limit(12);
        CHECK(!r.reserve(Counter::command, 8) && !r.ready());
    }
    {
        Recovery r(partial.dir, scope, Open::resume);
        CHECK(r.reserve(Counter::command, 1) == 0);
        fs::resize_file(partial.dir / "anchor", 0);
        CHECK(r.accept(cmd, Time{6, 0}, effect).action == "storage_error");
        CHECK(!r.ready());
    }
    Temp interrupted;
    {
        Recovery r(interrupted.dir, scope, Open::install);
        rejected([&]{ (void)r.accept(cmd, Time{6, 0}, [](const Command&) {
            throw std::runtime_error("lost effect result");
        }); });
    }
    Recovery r(interrupted.dir, scope, Open::resume);
    CHECK(r.accept(cmd, Time{7, 0}, effect).action == "unknown");
    CHECK(r.accept(cmd, Time{21, 0}, effect).action == "outside");
    CHECK(!r.lookup(CommandId{0}).value().executed_at && effects == 4);
}

void authenticated() {
    Temp t;
    int effects = 0;
    const GatewayId a{"A"};
    for (unsigned boot : {1, 2}) {
        auto store = std::make_shared<Recovery>(t.dir, scope, boot == 1 ? Open::install : Open::resume);
        Router router(node, store->boot(), Tick{0});
        CHECK(router.advance(Tick{0}, store->boot(), {{a, 1, -50}}).status == Status::ok);
        CHECK(router.advance(Tick{5}, store->boot()).status == Status::ok);
        auto session = Session{store->reserve(Counter::session, 1).value()};
        auto seq = Sequence{store->reserve(Counter::sequence, 1).value()};
        Config cfg{3, 4, boot, node, {}, {session, seq}, {session, seq}};
        Dispatcher d(cfg, 2, [&](const Command&){ ++effects; }, store);
        v1::Frame f{session, seq, Attempt{1}, cmd, {}};
        auto p = d.seal(f, router.state()).value().bytes;
        auto bad = p;
        bad.back() ^= 1;
        CHECK(d.receive(router, a, v1::Kind::request, bad, Time{99, 0}).action == "auth");
        auto result = d.receive(router, a, v1::Kind::request, p, Time{5+boot, 0});
        CHECK(result.executed == WireTime{6});
        CHECK(result.action == (boot == 1 ? "execute" : "cached"));
        CHECK(effects == 1);
        f.sequence = Sequence{store->reserve(Counter::sequence, 1).value()};
        f.command = numbered(1);
        auto unsynced = d.seal(f, router.state()).value().bytes;
        CHECK(d.receive(router, a, v1::Kind::request, unsynced).action == "clock");
        CHECK(effects == 1 && !store->lookup(CommandId{1}));
        if (boot == 2) {
            store->write_limit(0);
            CHECK(!store->reserve(Counter::command, 1));
            f.sequence = Sequence{100};
            CHECK(!d.seal(f, router.state()));
        }
    }
}
} // namespace

int main(int argc, char** argv) {
    CHECK(argc == 2);
    std::string suite = argv[1];
    if (suite == "clock") clock_cases();
    else if (suite == "counters") counters();
    else if (suite == "interruptions") interruptions();
    else if (suite == "storage") storage();
    else if (suite == "authenticated") authenticated();
    else throw std::invalid_argument("suite");
}
