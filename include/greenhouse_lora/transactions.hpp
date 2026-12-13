#pragma once

#include "reports.hpp"
#include "storage.hpp"
#include <functional>
#include <map>

namespace greenhouse_lora {
namespace experiment { class Dispatcher; }
enum class Cut {
    none, before_prepare_commit, before_effect, after_effect,
    before_result_commit, after_result_commit
};

// Retain this object across simulated restarts. Never share between nodes.
class MemoryJournal final : public ExecutionStore {
public:
    MemoryJournal(NodeId node, std::size_t capacity);
    MemoryJournal(const MemoryJournal&) = delete;
    MemoryJournal& operator=(const MemoryJournal&) = delete;
    [[nodiscard]] Status advance(Tick now);
    [[nodiscard]] Status prepare(const Command& command) override;
    [[nodiscard]] Status complete(const CommandKey& key, WireTime when) override;
    [[nodiscard]] Status lookup(const CommandKey& key, Record& out) const override;
private:
    friend class Executor;
    NodeId node_;
    std::size_t capacity_;
    Tick now_{};
    std::optional<CommandId> highest_;
    std::map<CommandId, Record> records_;
};

struct Decision {
    std::string_view action; // Static literal. Only execute/cached carry a receipt.
    std::optional<WireTime> executed = {};
    v1::Result frame = v1::Result::ok;
};

class Executor {
public:
    using Effect = std::function<void(const Command&)>;
    Executor(MemoryJournal& store, Effect effect);
    [[nodiscard]] Decision query(const Command& command, Tick now);
    [[nodiscard]] Decision accept(const Command& command, Tick now, Cut cut = Cut::none);
    [[nodiscard]] Decision receive(const Router& router, v1::ReceiveWindow& window,
                                   const GatewayId& source, const Notice& seen,
                                   std::string_view raw, Cut cut = Cut::none);
private:
    MemoryJournal& store_;
    Effect effect_;
};

enum class Outcome { pending, confirmed, unknown, not_sent, expired };

class Transaction {
public:
    Transaction(Command command, std::uint32_t timeout, Retry retry = {});
    // Process incoming receipts before polling for a timeout at the same tick.
    [[nodiscard]] std::optional<v1::Frame> poll(Tick now, const Notice& path,
                                                 Session session, Sequence sequence);
    [[nodiscard]] bool ack(const Router& router, v1::ReceiveWindow& window,
                           const GatewayId& source, const Notice& seen, std::string_view raw);
    Outcome outcome() const noexcept { return outcome_; }
    std::optional<WireTime> executed() const noexcept { return executed_; }
private:
    friend class experiment::Dispatcher;
    bool confirm(const Router& router, const GatewayId& source, const v1::Frame& f);
    Command command_;
    std::uint32_t timeout_;
    Retry retry_;
    Outcome outcome_ = Outcome::pending;
    std::optional<WireTime> executed_;
    std::optional<Notice> sent_path_;
    std::optional<Tick> last_, deadline_;
    Tick due_{};
    std::uint16_t round_ = 0;
    bool sent_ = false;

    bool active(Tick now);
};
} // namespace greenhouse_lora
