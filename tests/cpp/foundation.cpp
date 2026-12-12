#include <greenhouse_lora/clock.hpp>
#include <greenhouse_lora/storage.hpp>
#include <greenhouse_lora/version.hpp>

#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
#include <type_traits>

using namespace greenhouse_lora;

#define CHECK(expr) do { if (!(expr)) { \
    std::cerr << __FILE__ << ':' << __LINE__ << ": " #expr << '\n'; \
    std::exit(EXIT_FAILURE); \
} } while (false)

static_assert(!std::is_same_v<NodeId, GatewayId>);
static_assert(!std::is_same_v<Session, BootId>);
static_assert(!std::is_same_v<BootId, PathVersion>);
static_assert(!std::is_same_v<Sequence, CommandId>);
static_assert(sizeof(Session) == 4 && sizeof(Sequence) == 4 && sizeof(CommandId) == 4);
static_assert(sizeof(Attempt) == 2 && sizeof(WireTime) == 4 && sizeof(Tick) == 8);

class ManualClock final : public Clock {
    Tick tick{};
public:
    Tick now() const noexcept override { return tick; }
    Status set(Tick next) {
        if (next < tick) return Status::invalid_argument;
        tick = next;
        return Status::ok;
    }
};

void test_clock() {
    ManualClock manual;
    const Clock& clock = manual;
    CHECK(clock.now() == Tick{0});
    Tick result{42};
    constexpr Tick last{UINT64_MAX};
    CHECK(checked_add(clock.now(), UINT64_MAX, result) == Status::ok);
    CHECK(result == last);
    CHECK(manual.set(last) == Status::ok);
    CHECK(manual.set(last) == Status::ok);
    CHECK(manual.set(Tick{0}) == Status::invalid_argument);
    CHECK(clock.now() == last);
    CHECK(checked_add(clock.now(), 1, result) == Status::overflow);
    CHECK(result == last);
}

Command sample() {
    return {{NodeId{"n"}, CommandId{0}}, "sample", WireTime{0}, WireTime{10}};
}

void test_command() {
    auto c = sample();
    c.key.number = CommandId{UINT32_MAX};
    c.issued = WireTime{1};
    c.expires = WireTime{UINT32_MAX};
    CHECK(!valid_at(c, Tick{0}));
    CHECK(valid_at(c, Tick{1}));
    CHECK(valid_at(c, Tick{UINT32_MAX - 1}));
    CHECK(!valid_at(c, Tick{UINT32_MAX}));
    CHECK(!valid_at(c, Tick{UINT64_MAX}));
    c.key.node.value = std::string(29, 'n') + "叶";
    c.payload.assign(59, 'x');
    CHECK(validate(c) == Status::ok);
    c.payload += 'x';
    CHECK(validate(c) == Status::invalid_argument);
    c.payload = "x";
    c.key.node.value += 'n';
    CHECK(validate(c) == Status::invalid_argument);
    c.key.node.value.clear();
    CHECK(validate(c) == Status::invalid_argument);
    c = sample();
    c.payload.clear();
    CHECK(validate(c) == Status::invalid_argument);
    c = sample();
    c.issued = c.expires;
    CHECK(validate(c) == Status::invalid_argument);
}

// The backing slot outlives a simulated restart of the adapter.
class MemoryStore final : public ExecutionStore {
    std::optional<Record>& slot;
public:
    explicit MemoryStore(std::optional<Record>& backing) : slot(backing) {}
    bool offline = false;

    Status prepare(const Command& c) override {
        if (offline) return Status::storage_error;
        if (validate(c) != Status::ok) return Status::invalid_argument;
        if (!slot) {
            slot = Record{c, std::nullopt};
            return Status::ok;
        }
        const auto& saved = slot->command;
        if (!(saved.key == c.key)) return Status::full;
        return saved.payload == c.payload && saved.issued == c.issued && saved.expires == c.expires
            ? Status::already_exists : Status::conflict;
    }

    Status complete(const CommandKey& key, WireTime when) override {
        if (offline) return Status::storage_error;
        if (!slot || !(slot->command.key == key)) return Status::not_found;
        if (slot->executed_at) return Status::already_exists;
        if (when < slot->command.issued || when >= slot->command.expires)
            return Status::invalid_argument;
        slot->executed_at = when;
        return Status::ok;
    }

    Status lookup(const CommandKey& key, Record& out) const override {
        if (offline) return Status::storage_error;
        if (!slot || !(slot->command.key == key)) return Status::not_found;
        out = *slot;
        return Status::ok;
    }
};

void test_storage() {
    std::optional<Record> backing;
    const auto key = sample().key;
    Record out{};
    {
        MemoryStore adapter(backing);
        ExecutionStore& store = adapter;
        auto c = sample();
        adapter.offline = true;
        CHECK(store.prepare(c) == Status::storage_error);
        adapter.offline = false;
        CHECK(store.lookup(key, out) == Status::not_found);
        CHECK(store.complete(key, WireTime{0}) == Status::not_found);
        CHECK(store.prepare(c) == Status::ok);
        c.payload = "changed";
        CHECK(store.prepare(c) == Status::conflict);
        c = sample();
        c.expires = WireTime{11};
        CHECK(store.prepare(c) == Status::conflict);
        c.key.node.value = "other";
        CHECK(store.prepare(c) == Status::full);
        CHECK(store.complete(c.key, WireTime{0}) == Status::not_found);
        CHECK(store.complete(key, WireTime{10}) == Status::invalid_argument);
        adapter.offline = true;
        CHECK(store.complete(key, WireTime{0}) == Status::storage_error);
        CHECK(store.lookup(key, out) == Status::storage_error);
    }
    MemoryStore reopened(backing);
    CHECK(reopened.lookup(key, out) == Status::ok);
    CHECK(!out.executed_at && out.command.payload == "sample");
    CHECK(reopened.prepare(sample()) == Status::already_exists);

    // Separate known-success case. Never retry the uncertain action above.
    std::optional<Record> fresh;
    MemoryStore writer(fresh);
    CHECK(writer.prepare(sample()) == Status::ok);
    CHECK(writer.complete(key, WireTime{0}) == Status::ok);
    MemoryStore reader(fresh);
    CHECK(reader.complete(key, WireTime{1}) == Status::already_exists);
    CHECK(reader.prepare(sample()) == Status::already_exists);
    CHECK(reader.lookup(key, out) == Status::ok);
    CHECK(out.executed_at == WireTime{0});
    out.command.payload.clear();
    CHECK(reader.lookup(key, out) == Status::ok);
    CHECK(out.command.payload == "sample");
}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    CHECK(version() == "0.1.0");
    const std::string name = argv[1];
    if (name == "clock") test_clock();
    else if (name == "command") test_command();
    else if (name == "storage") test_storage();
    else return EXIT_FAILURE;
}
