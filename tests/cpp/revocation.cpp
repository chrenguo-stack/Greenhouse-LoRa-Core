#include <greenhouse_lora/dispatch.hpp>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>

using namespace greenhouse_lora;
using namespace greenhouse_lora::experiment;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

namespace {
struct Temp {
    char name[40] = "/tmp/n3l-revoke-XXXXXX";
    Temp() { CHECK(mkdtemp(name)); }
    ~Temp() { std::filesystem::remove_all(name); }
};
using K = v1::Kind;
const NodeId n{"n00"};
const GatewayId a{"A"};
const GatewayTrust trust{{1},{a,GatewayId{"B"}}};
const Scope scope{3,4,n,4};
const Command cmd{{n,CommandId{1}},"sample",WireTime{5},WireTime{15}};
Config cfg(unsigned g) {
    return {3,4,g,n,{}, {Session{g},Sequence{0}}, {Session{g},Sequence{0}}};
}
void step(Router& r, unsigned t) {
    CHECK(r.advance(Tick{t},r.state().boot).status == Status::ok);
}
struct ActiveRoute : Router {
    explicit ActiveRoute(BootId boot) : Router(n,boot,Tick{0},RoutingConfig{5,100,1}) {
        CHECK(advance(Tick{0},boot,{{a,1,-50}}).status == Status::ok);
        step(*this,5);
    }
};
std::string hop(unsigned g, K kind, const Router& r, const Packet& p) {
    auto key = issue_forward_key(trust,cfg(g),a,kind).value();
    return forward_packet(key,r.state(),kind,p.bytes).value();
}
enum class Event { delivered, lost, uncertain, no_clock, delayed };
void scenario(Event event) {
    Temp tmp;
    auto open = [&](const char* path, Open mode) {
        return std::make_shared<Recovery>(std::filesystem::path(tmp.name)/path,scope,mode);
    };
    auto cs = open("controller",Open::install);
    auto ns = open("node",Open::install);
    ActiveRoute cr(ns->boot()), nr(ns->boot());
    unsigned effects = 0;
    auto effect = [&](const Command&){ ++effects; };
    Dispatcher c(cfg(1),2,effect,cs,trust,ControlEnd::controller);
    auto id = cmd.key.number;
    auto long_cmd = cmd;
    long_cmd.expires = WireTime{16};
    CHECK(c.add(long_cmd,10) == Status::invalid_argument);
    CHECK(c.add(cmd,10) == Status::ok);
    v1::Frame raw{Session{1},Sequence{0},Attempt{1},cmd,{}};
    CHECK(!c.seal(raw,cr.state()));
    auto packet = hop(1,K::request,cr,c.poll(id,cr,Sequence{0}).value());
    CHECK(c.receive(cr,a,K::request,packet,Time{5,0}).action == "direction");
    CHECK(!c.revoke_if_current({9,4,n,4},Session{1}));
    CHECK(!c.revoke_if_current({3,9,n,4},Session{1}));
    CHECK(!c.revoke_if_current({3,4,NodeId{"other"},4},Session{1}));
    CHECK(!c.revoke_if_current(scope,Session{2}));
    CHECK(c.revoke_if_current(scope,Session{1}));
    CHECK(c.revoke_if_current(scope,Session{1}));
    CHECK(c.outcome(id) == Outcome::unknown);
    CHECK(!c.poll(id,cr,Sequence{1}));
    CHECK(c.add(cmd,5) == Status::invalid_argument);
    {
        Dispatcher d(cfg(1),2,effect,ns,trust,ControlEnd::node);
        CHECK(d.add(cmd,5) == Status::invalid_argument);
        CHECK(!d.seal(raw,nr.state()));
        CHECK(d.receive(nr,a,K::receipt,packet).action == "direction");
        if (event == Event::delivered) CHECK(d.revoke_if_current(scope,Session{1}));
        unsigned now = event == Event::lost ? 15 : 14;
        step(nr,now);
        std::optional<Time> time = Time{now,event == Event::uncertain ? 1u : 0u};
        if (event == Event::no_clock) time.reset();
        auto result = d.receive(nr,a,K::request,packet,time);
        if (event == Event::delayed) {
            CHECK(result.action == "execute" && effects == 1);
            CHECK(d.receive(nr,a,K::request,packet,time).frame == v1::Result::duplicate);
            raw.executed_at = result.executed;
            auto reply = hop(1,K::receipt,nr,d.seal(raw,nr.state()).value());
            step(cr,14);
            CHECK(c.receive(cr,a,K::receipt,reply).action == "revoked");
            CHECK(c.outcome(id) == Outcome::unknown);
            CHECK(d.revoke_if_current(scope,Session{1}));
            raw.sequence = Sequence{1};
            CHECK(!d.seal(raw,nr.state()));
        } else {
            CHECK(result.action == (event == Event::delivered ? "revoked" :
                                     event == Event::no_clock ? "clock" : "outside"));
            CHECK(effects == 0);
        }
    }

    ns.reset();
    ns = open("node",Open::resume);
    CHECK(ns->boot() != cs->boot());
    for (unsigned bad : {1,3}) {
        try {
            Dispatcher stale(cfg(bad),2,effect,ns,trust,ControlEnd::node);
            CHECK(false);
        } catch (const std::invalid_argument&) {}
    }
    Dispatcher fresh(cfg(2),2,effect,ns,trust,ControlEnd::node);
    Dispatcher sender(cfg(2),2,effect,cs,trust,ControlEnd::controller);
    CHECK(!fresh.revoke_if_current(scope,Session{1}));
    CHECK(!sender.revoke_if_current(scope,Session{1}));
    ActiveRoute tx(ns->boot()), rx(ns->boot());
    step(tx,16);
    step(rx,17);
    CHECK(fresh.receive(rx,a,K::request,packet,Time{17,0}).action == "source");
    Command next{{n,CommandId{2}},"status",WireTime{17},WireTime{27}};
    CHECK(sender.add(next,5) == Status::ok);
    CHECK(!sender.poll(next.key.number,tx,Sequence{0}));
    step(tx,17);
    auto wire = hop(2,K::request,tx,sender.poll(next.key.number,tx,Sequence{0}).value());
    auto done = fresh.receive(rx,a,K::request,wire,Time{17,0});
    CHECK(done.action == "execute" && effects == (event == Event::delayed ? 2u : 1u));
    auto ack = fresh.seal({Session{2},Sequence{0},Attempt{1},next,done.executed},rx.state());
    auto reply = hop(2,K::receipt,rx,ack.value());
    CHECK(fresh.revoke_if_current(scope,Session{2}));
    // A genuine receipt already in flight remains valid at the unaware controller.
    step(tx,18);
    CHECK(sender.receive(tx,a,K::receipt,reply).action == "confirmed");
    CHECK(sender.outcome(next.key.number) == Outcome::confirmed);
    sender.revoke();
    CHECK(sender.outcome(next.key.number) == Outcome::confirmed);
}

void node_first() {
    Temp tmp;
    auto path = std::filesystem::path(tmp.name);
    auto ns = std::make_shared<Recovery>(path/"node",scope,Open::install);
    unsigned effects = 0;
    auto effect = [&](const Command&){ ++effects; };
    ActiveRoute rx(ns->boot()), tx(ns->boot());
    Dispatcher d(cfg(1),2,effect,ns,trust,ControlEnd::node);
    {
        auto cs = std::make_shared<Recovery>(path/"controller",scope,Open::install);
        Dispatcher c(cfg(1),2,effect,cs,trust,ControlEnd::controller);
        CHECK(d.revoke_if_current(scope,Session{1}));
        CHECK(c.add(cmd,5) == Status::ok);
        auto p = hop(1,K::request,tx,c.poll(cmd.key.number,tx,Sequence{0}).value());
        CHECK(d.receive(rx,a,K::request,p,Time{5,0}).action == "revoked");
        Command waiting{{n,CommandId{2}},"status",WireTime{6},WireTime{16}};
        CHECK(c.add(waiting,5) == Status::ok);
        CHECK(c.revoke_if_current(scope,Session{1}));
        CHECK(c.outcome(waiting.key.number) == Outcome::not_sent);
        CHECK(c.outcome(cmd.key.number) == Outcome::unknown);
    }
    auto cs = std::make_shared<Recovery>(path/"controller",scope,Open::resume);
    CHECK(cs->boot() != ns->boot());
    try {
        Dispatcher stale(cfg(1),2,effect,cs,trust,ControlEnd::controller);
        CHECK(false);
    } catch (const std::invalid_argument&) {}
    Dispatcher c(cfg(2),2,effect,cs,trust,ControlEnd::controller);
    Dispatcher fresh(cfg(2),2,effect,ns,trust,ControlEnd::node);
    Command next{{n,CommandId{3}},"status",WireTime{6},WireTime{16}};
    step(tx,6);
    step(rx,6);
    CHECK(c.add(next,5) == Status::ok);
    auto p = hop(2,K::request,tx,c.poll(next.key.number,tx,Sequence{0}).value());
    CHECK(fresh.receive(rx,a,K::request,p,Time{6,0}).action == "execute");
    CHECK(effects == 1);
}

void legacy_sender() {
    Temp tmp;
    auto path = std::filesystem::path(tmp.name);
    auto cs = std::make_shared<Recovery>(path/"controller",scope,Open::install);
    auto ns = std::make_shared<Recovery>(path/"node",scope,Open::install);
    auto fail = [](const Command&){ CHECK(false); };
    Dispatcher legacy(cfg(1),2,fail,cs,trust);
    Dispatcher d(cfg(1),2,fail,ns,trust,ControlEnd::node);
    ActiveRoute tx(ns->boot()), rx(ns->boot());
    auto longer = cmd;
    longer.expires = WireTime{16};
    CHECK(legacy.add(longer,10) == Status::ok);
    auto wire = hop(1,K::request,tx,legacy.poll(longer.key.number,tx,Sequence{0}).value());
    CHECK(d.receive(rx,a,K::request,wire,Time{6,0}).action == "outside");
    CHECK(!ns->lookup(longer.key.number));
}

}

int main() {
    legacy_sender();
    node_first();
    for (auto e : {Event::delivered,Event::lost,Event::uncertain,Event::no_clock,Event::delayed})
        scenario(e);
}
