#include <greenhouse_lora/dispatch.hpp>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>

using namespace greenhouse_lora;
using namespace greenhouse_lora::experiment;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

namespace {
struct Temp {
    char name[40] = "/tmp/n3l-hop-XXXXXX";
    Temp() { CHECK(mkdtemp(name)); }
    ~Temp() { std::filesystem::remove_all(name); }
};
const NodeId node{"n00"};
const GatewayId a{"A"}, b{"B"};
const Command cmd{{node,CommandId{1}},"sample",WireTime{5},WireTime{20}};
Config config(unsigned gen) {
    return {3,4,gen,node,{}, {Session{gen},Sequence{0}}, {Session{gen},Sequence{0}}};
}
template<class F> void reject(F make) {
    try { make(); } catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("accepted invalid grant");
}
}

int main() {
    Temp tmp;
    GatewayTrust trust{{1},{a,b}};
    unsigned effects = 0;
    auto effect = [&](const Command&){ ++effects; };
    using K = v1::Kind;
    auto old_key = issue_forward_key(trust,config(1),a,K::request).value();
    // Python stdlib HMAC vector, deliberately opaque minimum-size D2 input.
    auto opaque = "D2" + std::string(59, '\0');
    Notice grant{node,BootId{1},PathVersion{1},a};
    auto vector = forward_packet(old_key,grant,K::request,opaque).value();
    CHECK(vector.substr(opaque.size()) == std::string("\xff\xa7\x57\x11\xb5\x06\x71\x42\x8e\xc1\xbd\xaf\x4e\xc6\xa8\xbf",16));
    CHECK(!forward_packet(old_key,grant,K::request,opaque+"x"+std::string(89,'x')));
    std::string old_packet;
    reject([&]{ Dispatcher d(config(1),2,effect,nullptr,trust); });
    {
        auto full = std::make_shared<Recovery>(std::filesystem::path(tmp.name)/"full",
            Scope{3,4,node,8},Open::install);
        CHECK(full->reserve(Counter::session,UINT32_MAX-1) == 1);
        Dispatcher last(config(UINT32_MAX),2,effect,full,trust);
        reject([&]{ Dispatcher wrapped(config(1),2,effect,full,trust); });
    }
    for (unsigned gen : {1,2}) {
        auto store = std::make_shared<Recovery>(std::filesystem::path(tmp.name)/"state",
            Scope{3,4,node,8},gen == 1 ? Open::install : Open::resume);
        auto cfg = config(gen);
        if (gen == 2) reject([&]{ Dispatcher d(config(1),2,effect,store,trust); });
        reject([&]{ Dispatcher d(cfg,2,effect,store,GatewayTrust{{1},{a,a}}); });
        reject([&]{ Dispatcher d(cfg,2,effect,store,GatewayTrust{{},{a,b}}); });
        Dispatcher d(cfg,2,effect,store,trust);
        Router r(node,store->boot(),Tick{0},RoutingConfig{5,100,1});
        auto step = [&](unsigned t, std::vector<Probe> p = {}) {
            CHECK(r.advance(Tick{t},store->boot(),p).status == Status::ok);
        };
        step(0,{{a,1,-50},{b,1,-70}});
        step(5);
        auto key = [&](GatewayId g, K kind) { return issue_forward_key(trust,cfg,g,kind).value(); };
        CHECK(!issue_forward_key(trust,cfg,GatewayId{"C"},K::request));
        CHECK(d.add(cmd,5,Retry{1,0}) == Status::ok);
        auto raw = d.poll(CommandId{1},r,Sequence{0}).value().bytes;
        auto wrap = [&](auto k, K kind, const std::string& p) {
            return forward_packet(k,r.state(),kind,p).value();
        };
        auto receive = [&](const std::string& p) {
            return d.receive(r,a,K::request,p,Time{gen == 1 ? 6u : 9u,0});
        };
        auto packet = wrap(key(a,K::request),K::request,raw);
        CHECK(raw.size() == 68 && packet.size() == 84);
        for (unsigned size : {128,129,166}) {
            auto large = cmd;
            large.payload.append(size-84,'x');
            auto part = d.seal({Session{gen},Sequence{size},Attempt{1},large,{}},r.state()).value();
            CHECK(part.over_budget == (size > 128));
            CHECK(wrap(key(a,K::request),K::request,part.bytes).size() == size);
        }
        CHECK(receive(raw).action == "source");
        CHECK(receive(wrap(key(b,K::request),K::request,raw)).action == "source");
        CHECK(receive(wrap(key(a,K::receipt),K::request,raw)).action == "source");
        CHECK(d.receive(r,b,K::request,packet,Time{6,0}).action == "source");
        CHECK(d.receive(r,a,K::receipt,packet).action == "source");
        auto high = d.seal({Session{gen},Sequence{999},Attempt{1},cmd,{}},r.state()).value().bytes;
        CHECK(receive(wrap(key(b,K::request),K::request,high)).action == "source");
        high.back() ^= 1;
        CHECK(receive(wrap(key(a,K::request),K::request,high)).action == "auth");
        for (std::size_t i=0; i<packet.size(); ++i) {
            auto bad = packet;
            bad[i] ^= 1;
            CHECK(receive(bad).action == "source");
            CHECK(receive(packet.substr(0,i)).action == "source");
        }
        if (gen == 2) {
            CHECK(receive(old_packet).action == "source");
            CHECK(receive(wrap(old_key,K::request,raw)).action == "source");
        } else old_packet = packet;
        CHECK(effects == gen-1);
        step(gen == 1 ? 6 : 9);
        auto result = receive(packet);
        CHECK(result.action == (gen == 1 ? "execute" : "cached"));
        CHECK(result.executed == WireTime{6} && effects == 1);
        CHECK(receive(packet).frame == v1::Result::duplicate);
        auto ack = d.seal({Session{gen},Sequence{0},Attempt{1},cmd,WireTime{6}},r.state()).value();
        auto reply = wrap(key(a,K::receipt),K::receipt,ack.bytes);
        step(gen == 1 ? 7 : 10);
        CHECK(d.receive(r,a,K::receipt,ack.bytes).action == "source");
        CHECK(d.outcome(CommandId{1}) == Outcome::pending);
        CHECK(d.receive(r,a,K::receipt,reply).action == "confirmed");
        // Only the controller observed the return leg. Duplicate ACKs cannot
        // create new success events or renew either node-side routing lease.
        CHECK(d.receive(r,a,K::receipt,reply).frame == v1::Result::duplicate);
        const auto before = r.state();
        step(gen == 1 ? 8 : 11,{{a,2,{}}});
        CHECK(r.admit(a,before) != Admission::allow);
        CHECK(d.receive(r,a,K::receipt,reply).action == "source");
        CHECK(d.receive(r,b,K::request,packet,Time{gen == 1 ? 8u : 11u,0}).action == "source");
        auto fresh = d.seal({Session{gen},Sequence{1000},Attempt{1},cmd,{}},r.state()).value();
        auto via_b = wrap(key(b,K::request),K::request,fresh.bytes);
        CHECK(d.receive(r,b,K::request,via_b,Time{gen == 1 ? 8u : 11u,0}).action == "cached");
        if (gen == 2) {
            Dispatcher newer(config(3),2,effect,store,trust);
            CHECK(d.receive(r,b,K::request,via_b,Time{11,0}).action == "revoked");
            CHECK(!d.seal({Session{gen},Sequence{1001},Attempt{1},cmd,{}},r.state()));
        }
        d.revoke();
        CHECK(!d.rotate(config(gen+1)));
        CHECK(d.receive(r,b,K::request,via_b,Time{gen == 1 ? 8u : 11u,0}).action == "revoked");
        CHECK(!d.seal({Session{gen},Sequence{1001},Attempt{1},cmd,{}},r.state()));
        CHECK(effects == 1);
        step(100);
        CHECK(!r.state().gateway);
        if (gen == 2) {
            store->write_limit(0);
            reject([&]{ Dispatcher invalid(config(4),2,effect,store,trust); });
            CHECK(!store->ready());
        }
    }
}
