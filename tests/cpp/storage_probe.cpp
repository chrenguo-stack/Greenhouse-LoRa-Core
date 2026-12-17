// Linux test executable only. Count successful filesystem calls in the linked snapshot code.
#include <greenhouse_lora/sample_store.hpp>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <unistd.h>

using namespace greenhouse_lora;
using namespace greenhouse_lora::sample;
using experiment::Open;
using Clock = std::chrono::steady_clock;
#define CHECK(x) do { if (!(x)) throw std::runtime_error(#x); } while (false)

namespace {
struct Counts { std::size_t bytes = 0, syncs = 0; };
Counts io;
struct Temp {
    char name[40] = "/tmp/n3l-budget-XXXXXX";
    Temp() { CHECK(mkdtemp(name)); }
    ~Temp() { std::filesystem::remove_all(name); }
};
std::map<std::string,std::vector<long long>> durations;
template<class F> void measure(const char* label, std::size_t commits, std::size_t bytes, F operation) {
    io = {};
    auto start = Clock::now();
    operation();
    auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-start).count();
    CHECK(io.bytes == bytes && io.syncs == commits*4);
    durations[label].push_back(us);
}
}
extern "C" ssize_t __real_write(int, const void*, size_t);
extern "C" int __real_fsync(int);
extern "C" ssize_t __wrap_write(int fd, const void* data, size_t size) {
    auto written = __real_write(fd,data,size);
    if (written > 0) io.bytes += written;
    return written;
}
extern "C" int __wrap_fsync(int fd) {
    auto rc = __real_fsync(fd);
    if (rc == 0) ++io.syncs;
    return rc;
}

int main() {
    Temp tmp;
    const std::filesystem::path dir(tmp.name);
    const NodeId node{"n00"};
    const GatewayId a{"A"};
    const Provision config{3,4,5,node,{},Session{1},Sequence{0},0};
    Router router(node,BootId{1},Tick{0});
    CHECK(router.advance(Tick{0},BootId{1},{{a,1,-50}}).status == Status::ok);
    CHECK(router.advance(Tick{5},BootId{1}).status == Status::ok);
    Store tx(dir/"tx",Open::install,config,Role::node,{240,0});
    Store rx(dir/"rx",Open::install,config,Role::receiver,{240,0});
    CHECK(tx.negotiate(rx.offer()) == Result::ok && rx.negotiate(tx.offer()) == Result::ok);
    experiment::Recovery r(dir/"control",{3,4,node,4},Open::install);
    measure("reserve",1,145,[&]{ CHECK(r.reserve(experiment::Counter::session,1) == 1); });
    const std::vector<Item> items{{1,-125,-2,1,0},{2,0,-2,2,1},{3,800,0,3,0},
                                  {4,3300,-3,4,0},{5,1,0,5,0}};
    unsigned effects = 0;
    for (unsigned i=0; i<128; ++i) {
        std::uint64_t id;
        measure("enqueue",1,142,[&]{ CHECK(tx.enqueue(i,0,items,id) == Result::ok && id == i); });
        std::string wire, ack;
        Batch out{};
        CHECK(tx.seal(id,router.state(),wire) == Result::ok);
        measure("receive",1,77+65*std::min(i+1,64u),[&]{
            CHECK(rx.receive(router,a,wire,out,ack) == Result::ok && out.id == id);
        });
        CHECK(tx.seal(id,router.state(),wire) == Result::ok);
        measure("duplicate",0,0,[&]{ CHECK(rx.receive(router,a,wire,out,ack) == Result::duplicate); });
        measure("confirm",1,77,[&]{ CHECK(tx.confirm(id,router,a,ack) == Result::ok); });
        unsigned t = 10 + 60*i;
        Command cmd{{node,CommandId{i}},"sample",WireTime{t},WireTime{t+10}};
        auto effect = [&](const Command&){ ++effects; };
        measure("execute",3,145+2*199,[&]{
            CHECK(r.accept(cmd,experiment::Time{t,0},effect).action == "execute");
        });
        measure("cached",1,199,[&]{
            CHECK(r.accept(cmd,experiment::Time{t+1,0},effect).action == "cached");
        });
    }
    CHECK(effects == 128);
    for (unsigned i=1; i<=12; ++i) {
        std::uint64_t id;
        measure("backlog",1,77+65*i,[&]{ CHECK(tx.enqueue(i,0,items,id) == Result::ok); });
    }
    std::string wire, ack;
    Batch out{};
    CHECK(tx.seal(128,router.state(),wire) == Result::ok);
    CHECK(rx.receive(router,a,wire,out,ack) == Result::ok);
    tx.write_limit(8);
    measure("partial",0,8,[&]{ CHECK(tx.confirm(128,router,a,ack) == Result::storage && !tx.ready()); });
    measure("isolated",0,0,[&]{ CHECK(tx.confirm(128,router,a,ack) == Result::storage); });
    for (auto& [label,values] : durations) {
        std::sort(values.begin(),values.end());
        auto rank = [&](unsigned p){ return values[(p*values.size()+99)/100-1]; };
        std::cout << label << " n=" << values.size() << " us p50/p95/p99/max "
                  << rank(50) << ' ' << rank(95) << ' ' << rank(99) << ' ' << values.back() << '\n';
    }
    std::cout << "sizeof Store/Recovery " << sizeof(Store) << ' ' << sizeof(r) << '\n';
}
