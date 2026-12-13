#include <greenhouse_lora/version.hpp>
#include <greenhouse_lora/dispatch.hpp>
#include <greenhouse_lora/samples.hpp>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>

using namespace greenhouse_lora;
using namespace greenhouse_lora::experiment;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

struct Temp {
    char name[40] = "/tmp/n3l-exit-XXXXXX";
    Temp() { CHECK(mkdtemp(name)); }
    ~Temp() { std::filesystem::remove_all(name); }
};

int main() {
    CHECK(version() == "0.1.0");
    Temp temp;
    const NodeId node{"n00"};
    const GatewayId a{"A"}, b{"B"};
    const Command first{{node, CommandId{1}}, "sample", WireTime{5}, WireTime{20}};
    auto second = first;
    second.key.number = CommandId{2};
    unsigned effects = 0;
    std::string old;
    for (unsigned boot : {1, 2}) {
        auto store = std::make_shared<Recovery>(std::filesystem::path(temp.name)/"journal",
            Scope{3,4,node,4}, boot == 1 ? Open::install : Open::resume);
        Router r(node, store->boot(), Tick{0}, RoutingConfig{5,100,1});
        auto step = [&](unsigned t, std::vector<Probe> probes = {}) {
            CHECK(r.advance(Tick{t}, store->boot(), probes).status == Status::ok);
        };
        step(0, {{a,1,-50},{b,1,-70}});
        step(5);
        Session s{store->reserve(Counter::session,1).value()};
        auto base = store->reserve(Counter::sequence,8).value();
        Config cfg{3,4,boot,node,{}, {s,Sequence{base}}, {s,Sequence{base}}};
        Dispatcher d(cfg,2,[&](const Command&){ ++effects; },store);
        auto request = [&](const std::string& p, unsigned time) {
            return d.receive(r,*r.state().gateway,v1::Kind::request,p,Time{time,0});
        };
        if (boot == 2) {
            CHECK(request(old,11).action == "auth");
            auto query = [&](unsigned i, unsigned time) {
                auto p = d.seal({s,Sequence{base+i},Attempt{1},first,{}},r.state());
                return request(p.value().bytes,time);
            };
            CHECK(query(0,8).action == "clock");
            auto result = query(1,11);
            CHECK(result.action == "cached" && result.executed == WireTime{6});
            CHECK(effects == 2);
            continue;
        }
        CHECK(d.add(first,4,Retry{1,0}) == Status::ok);
        CHECK(d.add(second,4,Retry{1,0}) == Status::ok);
        old = d.poll(CommandId{1},r,Sequence{base}).value().bytes;
        auto next = d.poll(CommandId{2},r,Sequence{base+1}).value().bytes;
        step(6);
        sample::Provision provision{3,4,boot,node,{},s,Sequence{base},0};
        sample::Endpoint tx(provision,sample::Role::node), rx(provision,sample::Role::receiver);
        CHECK(tx.negotiate(rx.offer()) == sample::Result::ok);
        CHECK(rx.negotiate(tx.offer()) == sample::Result::ok);
        sample::Batch batch{1,150,0,{{1,0,-2,1,0}}}, out{};
        std::string wire;
        CHECK(tx.seal(batch,r.state(),wire) == sample::Result::ok);
        CHECK(request(wire,6).action == "format");
        CHECK(rx.receive(r,a,old,out) != sample::Result::ok);
        CHECK(rx.receive(r,a,wire,out) == sample::Result::ok && out == batch);
        CHECK(d.receive(r,b,v1::Kind::request,old,Time{6,0}).action == "path");
        CHECK(request(old,6).action == "execute");
        CHECK(request(next,6).action == "execute");
        auto receipt = [&](const Command& cmd, unsigned i, Attempt attempt) {
            return d.seal({s,Sequence{base+i},attempt,cmd,WireTime{6}},r.state()).value().bytes;
        };
        auto stale = receipt(first,0,Attempt{1});
        auto ack = receipt(second,1,Attempt{1});
        step(7);
        CHECK(d.receive(r,a,v1::Kind::receipt,ack).action == "confirmed");
        step(8,{{a,2,{}}});
        CHECK(r.state().gateway.value().value == b.value);
        CHECK(d.receive(r,b,v1::Kind::receipt,stale).action == "auth");
        CHECK(d.outcome(CommandId{1}) == Outcome::pending);
        CHECK(tx.seal(batch,r.state(),wire) == sample::Result::ok);
        CHECK(rx.receive(r,b,wire,out) == sample::Result::duplicate);
        step(9);
        auto retry = d.poll(CommandId{1},r,Sequence{base+2}).value().bytes;
        auto result = request(retry,9);
        CHECK(result.action == "cached" && result.executed == WireTime{6});
        auto final_ack = receipt(first,2,Attempt{2});
        step(10);
        CHECK(d.receive(r,b,v1::Kind::receipt,final_ack).action == "confirmed");
        CHECK(effects == 2);
    }
}
