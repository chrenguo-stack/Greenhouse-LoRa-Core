#include <greenhouse_lora/sample_store.hpp>
#include <cstdlib>
#include <stdexcept>

using namespace greenhouse_lora;
using namespace greenhouse_lora::sample;
using experiment::Open;
namespace fs = std::filesystem;
#define CHECK(x) do { if (!(x)) throw std::runtime_error(#x); } while (false)

namespace {
struct Temp {
    char name[40] = "/tmp/n3l-ack-XXXXXX";
    Temp() { CHECK(mkdtemp(name)); }
    ~Temp() { fs::remove_all(name); }
};
const NodeId node{"n00"};
const GatewayId a{"A"}, b{"B"};
const std::vector<Item> items{{1,-125,-2,1,0}};
Provision config(unsigned session) {
    return {3,4,5,node,{},Session{session},Sequence{0},42};
}
struct Pair {
    Store tx, rx;
    Router route{node,BootId{1},Tick{0},RoutingConfig{5,100,1}};
    Pair(const fs::path& dir, Open mode, unsigned session)
        : tx(dir/"tx",mode,config(session),Role::node,{128,0}),
          rx(dir/"rx",mode,config(session),Role::receiver,{128,0}) {
        CHECK(route.advance(Tick{0},BootId{1},{{a,1,-50},{b,1,-70}}).status == Status::ok);
        CHECK(route.advance(Tick{5},BootId{1}).status == Status::ok);
        CHECK(tx.negotiate(rx.offer()) == Result::ok);
        CHECK(rx.negotiate(tx.offer()) == Result::ok);
    }
    std::string send(std::uint64_t id) {
        std::string packet;
        CHECK(tx.seal(id,route.state(),packet) == Result::ok);
        return packet;
    }
};
}

int main() {
    Temp tmp;
    std::string old,ack,wire;
    Batch out{};
    std::uint64_t id;
    {
        Pair p(tmp.name,Open::install,1);
        CHECK(p.tx.enqueue(12,0,items,id) == Result::ok && id == 42);
        CHECK(p.tx.enqueue(12,0,items,id) == Result::ok && id == 43);
        wire = p.send(42);
        CHECK(p.rx.receive(p.route,a,wire,out,old) == Result::ok && out.id == 42);
        CHECK(old == std::string("A1\x92\xf9\xeb\x7a\x45\x2b\xd6\x2e\xf6\x2b\x4a\x29\xbf\x0c\xb0\xff",18));
        ack = old;
        CHECK(p.rx.receive(p.route,a,wire,out,ack) == Result::replay && ack.empty());
        CHECK(p.tx.receive(p.route,a,wire,out,ack) == Result::direction && ack.empty());
        CHECK(p.rx.confirm(42,p.route,a,old) == Result::direction);
        CHECK(p.tx.confirm(42,p.route,b,old) == Result::path);
        Router restarted(node,BootId{2},Tick{0},RoutingConfig{5,100,1});
        CHECK(restarted.advance(Tick{0},BootId{2},{{a,1,-50}}).status == Status::ok);
        CHECK(restarted.advance(Tick{5},BootId{2}).status == Status::ok);
        CHECK(p.tx.confirm(42,restarted,a,old) == Result::auth);
        CHECK(p.tx.confirm(43,p.route,a,old) == Result::auth);
        CHECK(p.tx.confirm(42,p.route,a,old+"x") == Result::length);
        for (std::size_t i=0;i<old.size();++i) {
            auto bad = old;
            bad[i] ^= 1;
            CHECK(p.tx.confirm(42,p.route,a,bad) != Result::ok);
            CHECK(p.tx.confirm(42,p.route,a,old.substr(0,i)) == Result::length);
        }
        CHECK(p.tx.lookup(42) && p.tx.lookup(43));
        wire = p.send(42);
        out = {};
        CHECK(p.rx.receive(p.route,a,wire,out,wire) == Result::duplicate);
        CHECK(wire == old && out.items.empty());
        // Separate synthetic fixture, same identity but different content.
        auto other = config(1);
        other.next = Sequence{100};
        Store alt(fs::path(tmp.name)/"alt",Open::install,other,Role::node,{128,0});
        CHECK(alt.negotiate(p.rx.offer()) == Result::ok);
        CHECK(alt.enqueue(13,0,items,id) == Result::ok && id == 42);
        CHECK(alt.confirm(id,p.route,a,old) == Result::auth && alt.lookup(id));
        CHECK(alt.seal(id,p.route.state(),wire) == Result::ok);
        ack = old;
        CHECK(p.rx.receive(p.route,a,wire,out,ack) == Result::conflict && ack.empty());
    }
    {
        Pair p(tmp.name,Open::resume,2);
        CHECK(p.tx.confirm(42,p.route,a,old) == Result::auth);
        out = {};
        CHECK(p.rx.receive(p.route,a,p.send(42),out,ack) == Result::duplicate);
        CHECK(out.items.empty() && ack.size() == 18 && ack != old);
        CHECK(p.route.advance(Tick{6},BootId{1},{{a,2,{}}}).status == Status::ok);
        CHECK(p.tx.confirm(42,p.route,a,ack) == Result::path);
        CHECK(p.tx.confirm(42,p.route,b,ack) == Result::auth);
        CHECK(p.rx.receive(p.route,b,p.send(42),out,ack) == Result::duplicate);
        CHECK(p.tx.confirm(42,p.route,b,ack) == Result::ok);
        CHECK(p.tx.confirm(42,p.route,b,ack) == Result::stale);
        CHECK(!p.tx.lookup(42) && p.tx.lookup(43));
        p.rx.write_limit(8);
        CHECK(p.rx.receive(p.route,b,p.send(43),out,ack) == Result::storage);
        CHECK(ack.empty() && out.items.empty() && !p.rx.ready() && p.tx.lookup(43));
        CHECK(p.tx.confirm(43,p.route,b,ack) == Result::length);
        ack = old;
        CHECK(p.rx.receive(p.route,b,p.send(43),out,ack) == Result::storage && ack.empty());
    }
    {
        Pair p(tmp.name,Open::resume,3);
        CHECK(!p.tx.lookup(42) && p.rx.lookup(42) && !p.rx.lookup(43));
        CHECK(p.rx.receive(p.route,a,p.send(43),out,ack) == Result::ok && out.id == 43);
        p.tx.write_limit(0);
        CHECK(p.tx.confirm(43,p.route,a,ack) == Result::storage && !p.tx.ready());
    }
    {
        Pair p(tmp.name,Open::resume,4);
        CHECK(p.tx.lookup(43) && p.rx.lookup(43));
        CHECK(p.rx.receive(p.route,a,p.send(43),out,ack) == Result::duplicate);
        CHECK(p.tx.confirm(43,p.route,a,ack) == Result::ok);
        CHECK(p.tx.pending_ids().value().empty());
    }
}
