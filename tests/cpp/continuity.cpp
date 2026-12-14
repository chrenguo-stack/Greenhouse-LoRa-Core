#include <greenhouse_lora/sample_store.hpp>
#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <sys/wait.h>
#include <unistd.h>

using namespace greenhouse_lora;
using namespace greenhouse_lora::sample;
using experiment::Open;
namespace fs = std::filesystem;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

namespace {
struct Temp {
    char name[40] = "/tmp/n3l-sample-XXXXXX";
    Temp() { CHECK(mkdtemp(name)); }
    ~Temp() { fs::remove_all(name); }
};
const NodeId node{"n00"};
const GatewayId a{"A"}, b{"B"};
const Batch original{42,123456,0,{{1,-125,-2,1,0},{2,0,-2,2,1},{3,800,0,3,0},
                                 {4,3300,-3,4,0},{5,1,0,5,0}}};
Provision config(unsigned session) {
    return {3,4,5,node,{},Session{session},Sequence{0},42};
}
template<class F> void reject(F f) {
    try { f(); } catch (const std::exception&) { return; }
    throw std::runtime_error("unexpected open");
}
struct Pair {
    Store tx, rx;
    Router router;
    Pair(const fs::path& dir, unsigned gen, LinkBudget budget = {240,0})
        : tx(dir/"tx",Open::resume,config(gen),Role::node,{240,0}),
          rx(dir/"rx",gen == 2 ? Open::install : Open::resume,config(gen),Role::receiver,budget),
          router(node,BootId{gen},Tick{0},RoutingConfig{5,100,1}) {
        CHECK(router.advance(Tick{0},BootId{gen},{{a,1,-50},{b,1,-70}}).status == Status::ok);
        CHECK(router.advance(Tick{5},BootId{gen}).status == Status::ok);
        CHECK(tx.negotiate(rx.offer()) == Result::ok);
        CHECK(rx.negotiate(tx.offer()) == Result::ok);
    }
};
void restart(const fs::path& dir) {
    const auto child = fork();
    CHECK(child >= 0);
    if (!child) {
        Store tx(dir/"tx",Open::install,config(1),Role::node,{128,0});
        std::uint64_t id = 0;
        CHECK(tx.enqueue(original.time,original.clock,original.items,id) == Result::ok && id == 42);
        _exit(0);
    }
    int status;
    CHECK(waitpid(child,&status,0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    std::string old = "unchanged";
    std::string ack;
    Batch out{};
    {
        Pair p(dir,2,{128,1});
        CHECK(p.tx.pending_ids().value() == std::vector<std::uint64_t>{42});
        CHECK(!p.rx.pending_ids());
        CHECK(p.tx.seal(42,p.router.state(),old) == Result::length && old == "unchanged");
        CHECK(p.tx.lookup(42) == original);
    }
    {
        Pair p(dir,3,{128,0});
        auto longer = p.router.state();
        longer.gateway = GatewayId{"AB"};
        CHECK(p.tx.seal(42,longer,old) == Result::length);
        CHECK(p.tx.seal(42,p.router.state(),old) == Result::ok && old.size() == 128);
        CHECK(p.rx.receive(p.router,a,old,out,ack) == Result::ok && out == original);
        // Simulate loss of confirmation before both processes restart.
    }
    {
        Pair p(dir,4);
        out = {};
        CHECK(p.rx.receive(p.router,a,old,out,ack) == Result::auth);
        CHECK(p.router.advance(Tick{6},BootId{4},{{a,2,{}}}).status == Status::ok);
        std::string retry;
        CHECK(p.tx.seal(42,p.router.state(),retry) == Result::ok && retry != old);
        CHECK(p.rx.receive(p.router,b,retry,out,ack) == Result::duplicate && out.items.empty());
        CHECK(p.rx.lookup(42) == original);
        CHECK(p.tx.confirm(42,p.router,b,ack) == Result::ok && !p.tx.lookup(42));
        CHECK(p.tx.pending_ids().value().empty());
        std::uint64_t id = 0;
        CHECK(p.tx.enqueue(8,1,original.items,id) == Result::ok && id == 43);
        CHECK(p.tx.seal(id,p.router.state(),retry) == Result::ok);
        CHECK(p.rx.receive(p.router,b,retry,out,ack) == Result::ok && out.id == 43);
    }
    {
        Pair p(dir,5);
        CHECK(!p.tx.lookup(42) && p.tx.lookup(43)->time == 8);
        Endpoint changed(config(5),Role::node);
        CHECK(changed.negotiate(p.rx.offer()) == Result::ok);
        auto bad = original;
        ++bad.time;
        std::string wire;
        CHECK(changed.seal(bad,p.router.state(),wire) == Result::ok);
        CHECK(p.rx.receive(p.router,a,wire,out,ack) == Result::conflict && out.id == 43);
    }
}

void limits(const fs::path& dir) {
    for (auto slot : {32u,64u,128u,240u}) {
        for (unsigned extra=0; extra<=slot+1; ++extra) {
            LinkBudget link{slot,extra};
            CHECK(link.samples() == (extra >= slot ? 0u : std::min(128u,slot-extra)));
            CHECK(link.forwarded(68) == (extra+84 <= slot));
            CHECK(link.forwarded(150) == (extra+166 <= slot));
        }
    }
    CHECK((LinkBudget{240,SIZE_MAX}.samples() == 0));
    CHECK((!LinkBudget{240,0}.forwarded(SIZE_MAX)));
    CHECK((!LinkBudget{129,0}.forwarded(68)));
    for (unsigned slot : {32,64}) {
        Store small(dir/std::to_string(slot),Open::install,config(1),Role::node,{slot,0});
        Endpoint receiver(config(1),Role::receiver);
        CHECK(small.negotiate(receiver.offer()) == Result::incompatible);
        CHECK(receiver.negotiate(small.offer()) == Result::incompatible);
    }
    auto c = config(1);
    c.first_batch = UINT64_MAX;
    std::uint64_t id = 7;
    {
        Store tx(dir/"max",Open::install,c,Role::node,{128,0});
        CHECK(tx.enqueue(0,0,original.items,id) == Result::ok && id == UINT64_MAX);
    }
    c.session = Session{2};
    Store last(dir/"max",Open::resume,c,Role::node,{128,0});
    CHECK(last.enqueue(0,0,original.items,id) == Result::exhausted);
    Store tx(dir/"full",Open::install,config(1),Role::node,{128,0});
    for (unsigned i=0; i<12; ++i) CHECK(tx.enqueue(i,0,original.items,id) == Result::ok);
    CHECK(tx.enqueue(0,0,original.items,id) == Result::full && id == 53);
    Store rx(dir/"sink",Open::install,config(1),Role::receiver,{128,0});
    CHECK(tx.negotiate(rx.offer()) == Result::ok && rx.negotiate(tx.offer()) == Result::ok);
    Router route(node,BootId{1},Tick{0},RoutingConfig{5,100,1});
    CHECK(route.advance(Tick{0},BootId{1},{{a,1,-50}}).status == Status::ok);
    CHECK(route.advance(Tick{5},BootId{1}).status == Status::ok);
    auto deliver = [&](std::uint64_t number) {
        Batch out{};
        std::string packet, ack;
        CHECK(tx.seal(number,route.state(),packet) == Result::ok);
        CHECK(rx.receive(route,a,packet,out,ack) == Result::ok && out.id == number);
        CHECK(tx.confirm(number,route,a,ack) == Result::ok);
    };
    for (unsigned i=43; i<54; ++i) deliver(i);
    for (unsigned i=54; i<106; ++i) {
        CHECK(tx.enqueue(i,0,original.items,id) == Result::ok && id == i);
        deliver(id);
    }
    CHECK(tx.enqueue(0,0,original.items,id) == Result::full);
    deliver(42);
    CHECK(tx.enqueue(0,0,original.items,id) == Result::ok && id == 106);
}
void interrupted_writes(const fs::path& dir) {
    {
        Store start(dir/"tx",Open::install,config(1),Role::node,{240,0});
        std::uint64_t id;
        CHECK(start.enqueue(original.time,0,original.items,id) == Result::ok && id == 42);
    }
    std::string ack;
    Batch out = original;
    out.time = 0;
    std::string packet;
    {
        Pair p(dir,2);
        CHECK(p.tx.seal(42,p.router.state(),packet) == Result::ok);
        p.rx.write_limit(8);
        CHECK(p.rx.receive(p.router,a,packet,out,ack) == Result::storage && out.time == 0);
        CHECK(!p.rx.ready() && !p.rx.lookup(42));
    }
    {
        Pair p(dir,3);
        CHECK(!p.rx.lookup(42));
        CHECK(p.tx.seal(42,p.router.state(),packet) == Result::ok);
        CHECK(p.rx.receive(p.router,a,packet,out,ack) == Result::ok && out == original);
        p.tx.write_limit(0);
        CHECK(p.tx.confirm(42,p.router,a,ack) == Result::storage);
        CHECK(p.tx.seal(42,p.router.state(),packet) == Result::storage);
    }
    {
        Pair p(dir,4);
        CHECK(p.tx.lookup(42) == original);
        CHECK(p.tx.seal(42,p.router.state(),packet) == Result::ok);
        CHECK(p.rx.receive(p.router,a,packet,out,ack) == Result::duplicate);
        CHECK(p.tx.confirm(42,p.router,a,ack) == Result::ok);
        for (unsigned i=43; i<=106; ++i) {
            std::uint64_t id;
            CHECK(p.tx.enqueue(i,0,original.items,id) == Result::ok && id == i);
            CHECK(p.tx.seal(id,p.router.state(),packet) == Result::ok);
            CHECK(p.rx.receive(p.router,a,packet,out,ack) == Result::ok && out.id == i);
            CHECK(p.tx.confirm(id,p.router,a,ack) == Result::ok);
        }
    }
    {
        Pair p(dir,5);
        CHECK(!p.rx.lookup(42) && p.rx.lookup(43) && p.rx.lookup(106));
        Endpoint stale(config(5),Role::node);
        CHECK(stale.negotiate(p.rx.offer()) == Result::ok);
        CHECK(stale.seal(original,p.router.state(),packet) == Result::ok);
        CHECK(p.rx.receive(p.router,a,packet,out,ack) == Result::stale && out.id == 106);
    }
}
void isolation(const fs::path& dir) {
    auto open = [&](Provision p, Role role=Role::node) {
        Store test(dir/"tx",Open::resume,p,role,{240,0});
    };
    reject([&]{ open(config(5)); });
    reject([&]{ open(config(6),Role::receiver); });
    auto other = config(6);
    ++other.domain;
    reject([&]{ open(other); });
    other = config(6);
    other.first_batch = 0;
    reject([&]{ open(other); });
    other = config(6);
    --other.generation;
    reject([&]{ open(other); });
    auto missing = config(6);
    missing.first_batch.reset();
    reject([&]{ open(missing); });
    experiment::Scope scope{3,4,node,4};
    reject([&]{ experiment::Recovery r(dir/"tx",scope,Open::resume); });
    experiment::Recovery control(dir/"control",scope,Open::install);
    CHECK(control.claim_session(Session{1}));
    {
        Store tx(dir/"tx",Open::resume,config(6),Role::node,{240,0});
        reject([&]{ open(config(7)); });
        tx.write_limit(0);
        std::uint64_t id = 0;
        CHECK(tx.enqueue(1,0,original.items,id) == Result::storage && id == 0);
        CHECK(!tx.ready() && !tx.pending_ids());
    }
    CHECK(control.latest_session(Session{1}));
    CHECK(control.reserve(experiment::Counter::command,1) == 0);
    {
        Store tx(dir/"tx",Open::resume,config(7),Role::node,{240,0});
        std::uint64_t id;
        CHECK(tx.enqueue(1,0,original.items,id) == Result::ok && id == 44);
    }
    fs::resize_file(dir/"tx"/"anchor",0);
    reject([&]{ open(config(8)); });
}
}
int main() {
    Temp t;
    restart(t.name);
    limits(t.name);
    isolation(t.name);
    Temp interrupted;
    interrupted_writes(interrupted.name);
}
