// Replay SIM-06 with the real router, transaction, codec, windows and journal.
#include <greenhouse_lora/transactions.hpp>
#include <iostream>
#include <map>
#include <stdexcept>

using namespace greenhouse_lora;

struct Packet {
    Notice path;
    std::string raw;
};

std::string emit(unsigned tick, const Notice& path, const v1::Frame& frame) {
    std::string raw;
    if (v1::encode(frame, raw) != v1::Result::ok) throw std::runtime_error("encode");
    std::cout << ' ' << tick << ':' << path.gateway->value << ':';
    constexpr char digits[] = "0123456789abcdef";
    for (unsigned char byte : raw) std::cout << digits[byte >> 4] << digits[byte & 15];
    return raw;
}

const char* name(Outcome result) {
    switch (result) {
    case Outcome::confirmed: return "confirmed";
    case Outcome::unknown: return "unknown";
    case Outcome::not_sent: return "not_sent";
    case Outcome::expired: return "expired";
    default: throw std::runtime_error("unterminated transaction");
    }
}

void run(const std::string& scenario, unsigned number, unsigned down, unsigned up) {
    const NodeId node{"node"};
    const GatewayId a{"A"}, b{"B"};
    RoutingConfig config;
    config.ttl = 80;
    Router router(node, BootId{1}, Tick{0}, config);
    MemoryJournal store(node, 1);
    unsigned executions = 0;
    Executor executor(store, [&](const Command&) { ++executions; });
    v1::ReceiveWindow requests(node, v1::Kind::request), receipts(node, v1::Kind::receipt);
    if (requests.register_session(Session{1}) != v1::Result::ok ||
        receipts.register_session(Session{2}) != v1::Result::ok) throw std::runtime_error("session");

    const unsigned expiry = scenario == "expired_in_flight" ? 7 : 60;
    const unsigned start = scenario == "expired_before_send" ? 60 : 6;
    Command command{{node, CommandId{number}}, "sample", WireTime{6}, WireTime{expiry}};
    Transaction tx(command, 20, Retry{1, 1});
    std::multimap<unsigned, Packet> incoming, replies;
    unsigned sequence = 1, end = 0;
    std::cout << scenario << ' ' << number;
    for (unsigned t = 1; t <= 60; ++t) {
        std::vector<Probe> probes;
        if (t == 1 && scenario != "no_path") probes = {{a, 1, -50}, {b, 1, -70}};
        if (scenario == "handoff" && (t == 9 || t == 10)) probes = {{a, t - 7, {}}};
        if (router.advance(Tick{t}, BootId{1}, probes).status != Status::ok)
            throw std::runtime_error("advance");
        if (t < start) continue;
        const auto& path = router.state();

        auto [first, last] = incoming.equal_range(t);
        for (; first != last; ++first) {
            const auto& p = first->second;
            auto decision = executor.receive(router, requests, *p.path.gateway, p.path, p.raw);
            if (!decision.executed) continue;
            v1::Frame request;
            if (v1::decode(p.raw, request) != v1::Result::ok) throw std::runtime_error("request");
            const bool initial = request.attempt == Attempt{1};
            request.session = Session{2};
            request.executed_at = decision.executed;
            const Packet ack{path, emit(t, path, request)};
            if (scenario == "all_acks_lost" || (initial && scenario == "ack_loss")) continue;
            if (initial && scenario == "handoff") {
                replies.emplace(t + 21, ack);
                replies.emplace(t + 42, ack);
            } else {
                replies.emplace(t + 1 + up, ack);
                if (scenario == "duplicates") replies.emplace(t + 2 + up, ack);
            }
        }
        auto [reply, stop] = replies.equal_range(t);
        for (; reply != stop; ++reply) {
            const auto& p = reply->second;
            if (tx.ack(router, receipts, *p.path.gateway, p.path, p.raw) && end)
                throw std::runtime_error("reopened terminal result");
        }
        auto send = tx.poll(Tick{t}, path, Session{1}, Sequence{sequence});
        if (send) {
            ++sequence;
            Packet packet{path, emit(t, path, *send)};
            const bool initial = send->attempt == Attempt{1};
            if (scenario == "all_requests_lost" || (initial && scenario == "request_loss") ||
                (scenario == "sleep" && t % 27 != 0)) continue;
            const auto delay = initial && (scenario == "ack_loss" || scenario == "handoff") ? 0 : down;
            incoming.emplace(t + 1 + delay, packet);
            if (scenario == "duplicates") incoming.emplace(t + 2 + delay, packet);
        }
        if (!end && tx.outcome() != Outcome::pending) end = t;
    }
    if (executions > 1) throw std::runtime_error("repeated execution");
    std::cout << ' ' << name(tx.outcome()) << ' ' << end << ' ' << executions << ' ';
    if (tx.executed()) std::cout << std::uint32_t(*tx.executed());
    else std::cout << '-';
    std::cout << '\n';
}

int main() {
    unsigned number, down, up;
    std::string scenario;
    while (std::cin >> scenario >> number >> down >> up) run(scenario, number, down, up);
}
