// Host-only interface probes. No transport, credentials or hardware.
#include <greenhouse_lora/stream.hpp>
#include <greenhouse_lora/transactions.hpp>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>

using namespace greenhouse_lora;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

namespace {
const NodeId node{"n"};
const GatewayId gateway{"A"};

Command command(unsigned id) {
    return {{node, CommandId{id}}, "sample", WireTime{5}, WireTime{20}};
}

bool route_ack(bool by_id) {
    Router router(node, BootId{1}, Tick{0});
    CHECK(router.advance(Tick{0}, BootId{1}, {{gateway, 1, -50}}).status == Status::ok);
    CHECK(router.advance(Tick{5}, BootId{1}).status == Status::ok);
    const auto path = router.state();
    Transaction first(command(1), 6), second(command(2), 6);
    CHECK(first.poll(Tick{5}, path, Session{1}, Sequence{1}));
    CHECK(second.poll(Tick{5}, path, Session{1}, Sequence{2}));
    CHECK(router.advance(Tick{7}, BootId{1}).status == Status::ok);
    v1::ReceiveWindow rx(node, v1::Kind::receipt);
    CHECK(rx.register_session(Session{2}) == v1::Result::ok);
    v1::Frame reply{Session{2}, Sequence{9}, Attempt{1}, command(2), WireTime{6}};
    std::string raw;
    CHECK(v1::encode(reply, raw) == v1::Result::ok);
    Transaction* destination = &second;
    if (!by_id) {
        // Diagnostic only. Do not require a future implementation to lose this ACK.
        CHECK(!first.ack(router, rx, gateway, path, raw));
    } else {
        v1::Frame preview;
        CHECK(v1::decode(raw, preview) == v1::Result::ok);
        const std::map<CommandId, Transaction*> pending{
            {CommandId{1}, &first}, {CommandId{2}, &second}};
        CHECK(preview.kind() == v1::Kind::receipt && preview.command.key.node.value == node.value);
        destination = pending.at(preview.command.key.number);
        CHECK(!destination->ack(router, rx, GatewayId{"B"}, path, raw));
    }
    const bool accepted = destination->ack(router, rx, gateway, path, raw);
    CHECK(first.outcome() == Outcome::pending);
    if (by_id) {
        CHECK(accepted && second.executed() == WireTime{6});
        CHECK(!second.ack(router, rx, gateway, path, raw));
    }
    return accepted;
}

void interrupted_effect() {
    MemoryJournal journal(node, 2);
    int effects = 0;
    Executor original(journal, [&](const Command&) {
        ++effects;
        throw std::runtime_error("simulated interruption");
    });
    bool interrupted = false;
    try {
        (void)original.accept(command(1), Tick{6});
    } catch (const std::runtime_error&) {
        interrupted = true;
    }
    CHECK(interrupted);
    Executor reboot(journal, [&](const Command&) { ++effects; });
    const auto result = reboot.accept(command(1), Tick{7});
    CHECK(result.action == "unknown" && !result.executed && effects == 1);
    CHECK(reboot.accept(command(1), Tick{6}).action == "invalid");
    CHECK(reboot.accept(command(1), Tick{20}).action == "expired_request");
    auto reused = command(1);
    reused.expires = WireTime{30};
    CHECK(reboot.accept(reused, Tick{21}).action == "stale" && effects == 1);
}

void wire_limit() {
    auto c = command(1);
    c.key.node.value = std::string(29, 'n') + "叶";
    c.payload.assign(59, 'p');
    v1::Frame f{Session{1}, Sequence{0}, Attempt{1}, c, {}};
    std::string raw;
    CHECK(v1::encode(f, raw) == v1::Result::ok && raw.size() == 128);
    f.executed_at = WireTime{6};
    CHECK(v1::encode(f, raw) == v1::Result::ok && raw.size() == 128);
    f.command.payload += 'p';
    CHECK(v1::encode(f, raw) == v1::Result::payload);
}
} // namespace

int main() {
    std::cout << "sequential_ack=" << route_ack(false) << " by_id_ack=" << route_ack(true) << '\n';
    interrupted_effect();
    wire_limit();
    std::cout << "sizeof window=" << sizeof(v1::ReceiveWindow) << " stream=" << sizeof(v1::RxStream)
              << " router=" << sizeof(Router) << " queue=" << sizeof(ReportQueue)
              << " transaction=" << sizeof(Transaction) << " journal=" << sizeof(MemoryJournal)
              << " record=" << sizeof(Record) << '\n';
}
