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

void revoke_in_flight();

int main() {
    revoke_in_flight();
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

// A genuine late response is not evidence of execution in a new transaction.
void revoke_in_flight() {
    Temp temp;
    NodeId node{"n00"};
    GatewayId a{"A"}, b{"B"};
    auto store = std::make_shared<Recovery>(std::filesystem::path(temp.name)/"journal",
                                           Scope{3,4,node,4},Open::install);
    Router router(node,store->boot(),Tick{0},RoutingConfig{5,100,1});
    CHECK(router.advance(Tick{0},store->boot(),{{a,1,-50}}).status == Status::ok);
    auto advance = [&](unsigned t) {
        CHECK(router.advance(Tick{t},store->boot()).status == Status::ok);
    };
    GatewayTrust trust{{1},{a,b}};
    Command original{{node,CommandId{1}},"sample",WireTime{5},WireTime{20}};
    unsigned effects = 0;
    std::string late;
    using K = v1::Kind;
    for (unsigned gen : {1,2}) {
        Session session{gen};
        Config cfg{3,4,gen,node,{}, {session,Sequence{0}}, {session,Sequence{0}}};
        Dispatcher d(cfg,2,[&](const Command&){ ++effects; },store,trust);
        auto forward = [&](K direction, const Packet& p) {
            auto key = issue_forward_key(trust,cfg,a,direction).value();
            auto wire = forward_packet(key,router.state(),direction,p.bytes).value();
            CHECK(!p.over_budget && wire.size() == 84);
            return wire;
        };
        auto send = [&](const Command& c, unsigned seq, unsigned t, unsigned executed) {
            CHECK(d.add(c,5) == Status::ok);
            auto request = forward(K::request,d.poll(c.key.number,router,Sequence{seq}).value());
            advance(t);
            auto result = d.receive(router,a,K::request,request,Time{t,0});
            CHECK(result.action == (executed < t ? "cached" : "execute"));
            CHECK(result.executed == WireTime{executed});
            return forward(K::receipt,d.seal({session,Sequence{seq},Attempt{1},c,result.executed},
                                             router.state()).value());
        };
        if (gen == 1) {
            advance(5);
            late = send(original,0,6,6);
            d.revoke();
            advance(7);
            CHECK(d.receive(router,a,K::receipt,late).action == "revoked");
            CHECK(d.outcome(CommandId{1}) == Outcome::pending && effects == 1);
        } else {
            advance(8);
            auto cached = send(original,0,9,6);
            advance(10);
            CHECK(d.receive(router,a,K::receipt,late).action == "source");
            CHECK(d.receive(router,a,K::receipt,cached).action == "mismatch");
            CHECK(store->lookup(CommandId{1}).value().executed_at == WireTime{6});
            CHECK(d.outcome(CommandId{1}) == Outcome::pending && effects == 1);
            // Independent command, never a reissue of the uncertain action.
            Command other{{node,CommandId{2}},"status",WireTime{11},WireTime{25}};
            advance(11);
            auto reply = send(other,1,12,12);
            advance(13);
            CHECK(d.receive(router,a,K::receipt,reply).action == "confirmed");
            CHECK(d.outcome(CommandId{2}) == Outcome::confirmed && effects == 2);
            CHECK(d.outcome(CommandId{1}) == Outcome::pending);
        }
    }
}
