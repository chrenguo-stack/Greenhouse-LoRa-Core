#include <greenhouse_lora/samples.hpp>
#include <greenhouse_lora/dispatch.hpp>
#include <fstream>
#include <map>
#include <stdexcept>
#include <type_traits>

using namespace greenhouse_lora;
using namespace greenhouse_lora::sample;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

namespace {
static_assert(!std::is_copy_constructible_v<Endpoint>);
const GatewayId A{"A"}, B{"B"};
const Batch original{42, 1234, 0, {{1, -125, -2, 1, 0}, {2, 0, -2, 2, 1}}};
const Batch five{0, UINT64_MAX, 1, {{1, -5000, -2, 1, 0}, {2, 10000, -2, 2, 0},
                  {3, 200000, 0, 3, 0}, {4, 60000, -3, 4, 0}, {5, INT32_MIN, 0, 5, 0}}};
std::map<std::string, std::string> fixtures;

Provision config(std::string name = "n") {
    return {3, 4, 5, NodeId{name}, {}, Session{7}, Sequence{9}, 0};
}
struct Pair {
    Router router;
    Endpoint tx, rx;
    explicit Pair(Provision c = config(), unsigned limit = 128)
        : router(c.node, BootId{1}, Tick{0}), tx(c, Role::node),
          rx(c, Role::receiver, Capabilities{2, 2, 1, 1, static_cast<std::uint8_t>(limit)}) {
        step(0, {{A, 1, -50}, {B, 1, -70}});
        step(5);
        CHECK(tx.negotiate(rx.offer()) == Result::ok);
        CHECK(rx.negotiate(tx.offer()) == Result::ok);
    }
    void step(unsigned t, std::vector<Probe> probes = {}) {
        CHECK(router.advance(Tick{t}, BootId{1}, probes).status == Status::ok);
    }
    std::string send(const Batch& batch) {
        std::string p;
        CHECK(tx.seal(batch, router.state(), p) == Result::ok);
        return p;
    }
    Result read(std::string_view p, Batch& b) {
        return rx.receive(router, *router.state().gateway, p, b);
    }
};

void vectors() {
    Pair pair;
    CHECK(pair.tx.offer() == fixtures.at("node"));
    CHECK(pair.rx.offer() == fixtures.at("receiver"));
    CHECK(pair.send(original) == fixtures.at("valid"));
    Batch out = five;
    for (auto name : {"dictionary","flags","count","quality","unit","scale","duplicate",
                      "missing","metric","truncated"}) {
        CHECK(pair.read(fixtures.at(name), out) == Result::invalid);
        CHECK(out == five);
    }
    CHECK(pair.rx.rejected() == 10);
    const auto& valid = fixtures.at("valid");
    for (std::size_t i = 0; i < valid.size(); ++i) {
        CHECK(pair.read(valid.substr(0, i), out) != Result::ok);
        for (int bit = 0; bit < 8; ++bit) {
            auto changed = valid;
            changed[i] ^= 1 << bit;
            CHECK(pair.read(changed, out) != Result::ok);
            CHECK(out == five);
        }
    }
    CHECK(pair.rx.rejected() == 10 + 9 * valid.size());
    CHECK(pair.read(fixtures.at("valid"), out) == Result::ok && out == original);
    CHECK(pair.read(fixtures.at("same_id_changed"), out) == Result::conflict);
    CHECK(out == original);
}

void dictionary() {
    Pair p;
    std::string out = "unchanged";
    auto reject = [&](Batch b) {
        CHECK(p.tx.seal(b, p.router.state(), out) == Result::invalid && out == "unchanged");
    };
    reject({0, 0, 0, {}});
    reject({0, 0, 2, original.items});
    for (auto item : std::vector<Item>{{1,-5001,-2,1,0}, {1,10001,-2,1,0}, {2,-1,-2,2,0},
             {2,10001,-2,2,0}, {3,200001,0,3,0}, {4,60001,-3,4,0}, {6,200001,0,6,0},
             {7,0,0,7,0}, {1,0,-1,1,0}, {1,0,-2,2,0}, {1,1,-2,1,1},
             {2,1,-2,2,2}, {2,0,-2,2,3}}) reject({0, 0, 0, {item}});
    reject({0, 0, 0, {five.items[1], five.items[0]}});
    reject({0, 0, 0, {five.items[0], five.items[0]}});
    Batch b;
    CHECK(p.read(p.send(five), b) == Result::ok && b == five);
    Batch extrema{1, 0, 0, {{1,10000,-2,1,0}, {2,0,-2,2,0}, {3,0,0,3,2},
                             {5,INT32_MAX,0,5,0}, {6,200000,0,6,0}}};
    CHECK(p.read(p.send(extrema), b) == Result::ok && b == extrema);
    CHECK(p.read(p.send(original), b) == Result::ok && b == original);
}

void limits() {
    Pair p(config("叶"));
    auto packet = p.send(five);
    CHECK(packet.size() == 128);
    Batch out;
    CHECK(p.read(packet, out) == Result::ok && out == five);
    CHECK(p.read(packet + "x", out) == Result::length);
    CHECK(p.read(packet.substr(0, 127), out) == Result::length);
    Pair over(config("叶n"));
    std::string wire = "old";
    CHECK(over.tx.seal(five, over.router.state(), wire) == Result::length && wire == "old");
    auto four = five;
    four.items.pop_back();
    CHECK(over.send(four).size() == 120);
    Pair narrow(config(), 98);
    CHECK(narrow.tx.seal(original, narrow.router.state(), wire) == Result::length);
    CHECK(narrow.read(fixtures.at("valid"), out) == Result::length);
    auto six = five;
    six.items.push_back({6, 1, 0, 6, 0});
    CHECK(p.tx.seal(six, p.router.state(), wire) == Result::length);
    // Cover every legal combined name size and all dictionary item counts.
    for (unsigned size = 2; size <= 64; ++size) {
        const unsigned n = size > 32 ? 32 : size - 1;
        Pair names(config(std::string(n, 'n')));
        auto grant = names.router.state();
        grant.gateway = GatewayId{std::string(size-n, 'g')};
        for (unsigned k = 1; k <= 6; ++k) {
            auto b = six;
            b.id = k;
            b.items.resize(k);
            auto bytes = 79 + size + 9*k;
            auto result = names.tx.seal(b, grant, wire);
            if (bytes <= 128) CHECK(result == Result::ok && wire.size() == bytes);
            else CHECK(result == Result::length);
        }
    }
    auto path = p.router.state();
    path.gateway = GatewayId{std::string(33,'a')};
    CHECK(p.tx.seal(four, path, wire) == Result::path);
    path.gateway = GatewayId{std::string(1, char(0xff))};
    CHECK(p.tx.seal(four, path, wire) == Result::path);
}

void compatibility() {
    Pair p;
    Endpoint start(config(), Role::node);
    std::string wire;
    CHECK(start.seal(original, p.router.state(), wire) == Result::stopped);
    CHECK(start.negotiate(start.offer()) == Result::auth);
    for (auto name : {"old","future","unknown","other"})
        CHECK(start.negotiate(fixtures.at(name)) == Result::incompatible);
    auto forged = p.rx.offer();
    forged[1] ^= 1;
    CHECK(start.negotiate(forged) == Result::auth);
    auto cfg = config();
    ++cfg.domain;
    Endpoint foreign(cfg, Role::receiver);
    CHECK(start.negotiate(foreign.offer()) == Result::auth);
    CHECK(start.rejected() == 8);
    auto packet = p.send(original);
    Batch out;
    CHECK(p.tx.receive(p.router, A, packet, out) == Result::direction);
    CHECK(p.rx.seal(original, p.router.state(), wire) == Result::direction);
    int effects = 0;
    experiment::Config control{3,4,5,{"n"},{},{Session{7},Sequence{9}},{Session{8},Sequence{9}}};
    experiment::Dispatcher d(control, 2, [&](const Command&){ ++effects; });
    CHECK(d.receive(p.router, A, v1::Kind::request, packet).action == "format" && !effects);
    v1::Frame request{Session{7}, Sequence{9}, Attempt{1},
                      {{{"n"}, CommandId{1}}, "sample", WireTime{5}, WireTime{20}}, {}};
    CHECK(v1::encode(request, wire) == v1::Result::ok);
    CHECK(p.read(wire, out) == Result::incompatible);
    auto sealed = d.seal(request, p.router.state()).value().bytes;
    CHECK(p.read(sealed, out) == Result::incompatible);
    CHECK(d.receive(p.router, A, v1::Kind::request, sealed).action == "execute" && effects == 1);
    for (auto i : {2, 3, 12, 25, 39, 46, 98}) {
        auto damaged = packet;
        damaged[i] ^= 1;
        CHECK(p.read(damaged, out) == (i <= 3 ? Result::incompatible : Result::auth));
    }
    // Both offers are authentic, but a different transcript must not open the packet.
    Pair alternate(config(), 127);
    CHECK(alternate.read(packet, out) == Result::auth);
    CHECK(p.rx.receive(p.router, B, packet, out) == Result::path);
    CHECK(p.read(packet, out) == Result::ok);
    p.tx.pause();
    p.rx.pause();
    CHECK(p.read(packet, out) == Result::stopped);
    CHECK(p.tx.negotiate(p.rx.offer()) == Result::stopped);
    CHECK(p.tx.resume(fixtures.at("old")) != Result::ok);
    CHECK(p.tx.seal(original, p.router.state(), wire) == Result::stopped);
    CHECK(p.rx.resume(p.tx.offer()) == Result::ok);
    CHECK(p.tx.resume(p.rx.offer()) == Result::ok);
    CHECK(p.read(packet, out) == Result::replay);
    auto retry = p.send(original);
    CHECK(retry != packet && p.read(retry, out) == Result::duplicate);
    CHECK(effects == 1);
}

void replay() {
    Pair p;
    Batch out;
    auto old = p.send(original);
    CHECK(p.read(old, out) == Result::ok);
    CHECK(p.read(old, out) == Result::replay);
    auto changed = original;
    ++changed.time;
    std::string wire;
    CHECK(p.tx.seal(changed, p.router.state(), wire) == Result::conflict);
    auto lost = original;
    ++lost.id;
    (void)p.send(lost);
    p.step(6, {{A,2,{}}});
    p.step(7, {{A,3,{}}});
    CHECK(p.router.state().gateway->value == "B");
    CHECK(p.read(old, out) == Result::path);
    auto retry = p.send(original);
    CHECK(p.read(retry, out) == Result::duplicate && out == original);
    CHECK(p.read(p.send(lost), out) == Result::ok && out == lost);
    Pair reverse;
    std::vector<std::string> delayed;
    for (unsigned i = 0; i <= 64; ++i) {
        auto b = original;
        b.id = i;
        delayed.push_back(reverse.send(b));
    }
    CHECK(reverse.read(delayed[64], out) == Result::ok && out.id == 64);
    CHECK(reverse.read(delayed[1], out) == Result::ok && out.id == 1);
    CHECK(reverse.read(delayed[1], out) == Result::replay);
    CHECK(reverse.read(delayed[0], out) == Result::replay);
    auto newer = original;
    newer.id += 64;
    CHECK(p.read(p.send(newer), out) == Result::ok && out == newer);
    CHECK(p.tx.seal(original, p.router.state(), wire) == Result::stale);
    auto cfg = config();
    cfg.first_batch = 43;
    cfg.session = Session{8};
    cfg.next = Sequence{UINT32_MAX};
    Pair reboot(cfg);
    CHECK(reboot.tx.seal(original, reboot.router.state(), wire) == Result::stale);
    CHECK(reboot.read(old, out) == Result::auth);
    newer.id = UINT64_MAX;
    CHECK(reboot.read(reboot.send(newer), out) == Result::ok && out == newer);
    CHECK(reboot.tx.seal(newer, reboot.router.state(), wire) == Result::exhausted);
    cfg.first_batch.reset();
    Endpoint no_floor(cfg, Role::node);
    CHECK(no_floor.negotiate(reboot.rx.offer()) == Result::stopped);
}
} // namespace

int main(int argc, char** argv) {
    CHECK(argc == 3);
    std::ifstream file(argv[2]);
    std::string key, hex;
    while (file >> key >> hex) {
        CHECK(hex.size() % 2 == 0);
        for (std::size_t i = 0; i < hex.size(); i += 2)
            fixtures[key].push_back(static_cast<char>(std::stoul(hex.substr(i, 2), nullptr, 16)));
    }
    CHECK(fixtures.size() == 18);
    std::string suite = argv[1];
    if (suite == "vectors") vectors();
    else if (suite == "dictionary") dictionary();
    else if (suite == "limits") limits();
    else if (suite == "compatibility") compatibility();
    else if (suite == "replay") replay();
    else throw std::invalid_argument("suite");
}
