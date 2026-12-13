#include <greenhouse_lora/recovery.hpp>
#include "snapshot.hpp"
#include <stdexcept>
#include <utility>

namespace greenhouse_lora::experiment {
namespace {
constexpr std::uint64_t end32 = std::uint64_t{1} << 32;
constexpr std::size_t max_records = 4096;

void require(bool ok) {
    if (!ok) throw std::runtime_error("recovery state unavailable or inconsistent");
}

void put(std::string& out, std::uint64_t n) {
    for (int shift = 56; shift >= 0; shift -= 8) out.push_back(static_cast<char>(n >> shift));
}

std::string_view take(std::string_view& input, std::size_t n) {
    require(n <= input.size());
    auto part = input.substr(0, n);
    input.remove_prefix(n);
    return part;
}

std::uint64_t get(std::string_view& input) {
    std::uint64_t n = 0;
    for (unsigned char b : take(input, 8)) n = (n << 8) | b;
    return n;
}
} // namespace

std::optional<std::uint64_t> successor(std::uint64_t value) {
    if (value == UINT64_MAX) return {};
    return value + 1;
}

Recovery::Recovery(const std::filesystem::path& dir, Scope scope, Open mode)
    : scope_(std::move(scope)) {
    require(scope_.capacity && scope_.capacity <= max_records);
    // Apply the same strict node name checks as the codec.
    (void)v1::ReceiveWindow(scope_.node, v1::Kind::request);
    require(mode == Open::install || mode == Open::resume);
    file_ = std::make_unique<detail::Snapshot>(dir, mode == Open::install,
                                              256 + scope_.capacity * (8 + v1::max_length));
    if (mode == Open::resume) restore(file_->load());
    auto next = successor(boot_);
    require(next.has_value());
    boot_ = *next;
    require(commit());
}

Recovery::~Recovery() = default;

std::string Recovery::encode() const {
    std::string out = "N3L-R1";
    put(out, scope_.domain);
    put(out, scope_.controller);
    put(out, scope_.capacity);
    put(out, scope_.node.value.size());
    out += scope_.node.value;
    for (auto n : {boot_, low_, center_, high_, accepted_}) put(out, n);
    for (auto n : next_) put(out, n);
    put(out, records_.size());
    for (const auto& pair : records_) {
        const auto& r = pair.second;
        // v1 request/receipt distinguishes pending from completed, even at t=0.
        std::string raw;
        require(v1::encode({Session{1}, Sequence{0}, Attempt{1}, r.command, r.executed_at},
                           raw) == v1::Result::ok);
        put(out, raw.size());
        out += raw;
    }
    return out;
}

void Recovery::restore(std::string_view input) {
    require(take(input, 6) == "N3L-R1" && get(input) == scope_.domain &&
            get(input) == scope_.controller && get(input) == scope_.capacity);
    auto size = get(input);
    require(size == scope_.node.value.size() && take(input, size) == scope_.node.value);
    boot_ = get(input);
    low_ = get(input);
    center_ = get(input);
    high_ = get(input);
    accepted_ = get(input);
    require(boot_ && low_ <= center_ && center_ <= high_ && accepted_ <= end32);
    for (auto& n : next_) {
        n = get(input);
        require(n <= end32);
    }
    auto count = get(input);
    require(next_[2] && count <= scope_.capacity);
    while (count--) {
        auto length = get(input);
        v1::Frame frame;
        require(length <= v1::max_length &&
                v1::decode(take(input, length), frame) == v1::Result::ok);
        auto id = frame.command.key.number;
        require(frame.command.key.node.value == scope_.node.value && std::uint32_t(id) < accepted_);
        require(records_.emplace(id, Record{frame.command, frame.executed_at}).second);
    }
    require(input.empty());
}

bool Recovery::commit() {
    if (isolated_) return false;
    isolated_ = true;
    try {
        if (!file_->save(encode(), limit_)) return false;
        isolated_ = false;
        return true;
    } catch (const std::runtime_error&) {
        return false;
    }
}

std::optional<PathVersion> Recovery::next_path() {
    auto next = successor(path_);
    if (!next || isolated_) return {};
    path_ = *next;
    return PathVersion{path_};
}

std::optional<std::uint32_t> Recovery::reserve(Counter key, std::uint32_t count) {
    auto i = static_cast<std::size_t>(key);
    if (isolated_ || !count || i >= next_.size() || count > end32 - next_[i]) return {};
    auto first = next_[i];
    next_[i] += count;
    if (!commit()) return {};
    return static_cast<std::uint32_t>(first);
}

bool Recovery::claim_session(Session expected) {
    return next_[static_cast<std::size_t>(Counter::session)] == std::uint32_t(expected) &&
           reserve(Counter::session, 1).has_value();
}

bool Recovery::latest_session(Session s) const noexcept {
    return s != Session{0} && ready() &&
           next_[static_cast<std::size_t>(Counter::session)] == std::uint64_t(s) + 1;
}

std::optional<Record> Recovery::lookup(CommandId id) const {
    require(!isolated_);
    auto it = records_.find(id);
    if (it == records_.end()) return {};
    return it->second;
}

Decision Recovery::accept(const Command& c, std::optional<Time> time, const Executor::Effect& effect,
                          const Checkpoint& checkpoint) {
    if (isolated_) return {"storage_error"};
    std::string raw;
    if (executing_ || !effect || c.key.node.value != scope_.node.value ||
        validate(c) != Status::ok ||
        v1::encode({Session{1}, Sequence{0}, Attempt{1}, c, {}}, raw) != v1::Result::ok)
        return {"invalid"};
    if (!time || time->estimate < time->error || time->estimate > UINT64_MAX - time->error)
        return {"clock"};
    auto low = time->estimate - time->error, high = time->estimate + time->error;
    if (low < low_ || time->estimate < center_ || high < high_) return {"clock"};
    low_ = low;
    center_ = time->estimate;
    high_ = high;
    for (auto it = records_.begin(); it != records_.end();) {
        if (it->second.executed_at && low >= std::uint32_t(it->second.command.expires))
            it = records_.erase(it);
        else ++it;
    }
    if (!commit()) return {"storage_error"};
    if (low < std::uint32_t(c.issued) || high >= std::uint32_t(c.expires)) return {"outside"};
    auto id = c.key.number;
    if (auto existing = lookup(id)) {
        const auto& saved = existing->command;
        if (saved.payload != c.payload || saved.issued != c.issued || saved.expires != c.expires)
            return {"conflict"};
        if (!existing->executed_at) return {"unknown"};
        return {"cached", existing->executed_at};
    }
    if (std::uint32_t(id) < accepted_) return {"stale"};
    if (records_.size() == scope_.capacity) return {"full"};

    executing_ = true;
    struct Reset { bool& active; ~Reset() { active = false; } } reset{executing_};
    auto mark = [&](Cut stage) { if (checkpoint) checkpoint(stage); };
    mark(Cut::before_prepare_commit);
    auto& record = records_.emplace(id, Record{c, {}}).first->second;
    accepted_ = std::uint64_t(id) + 1;
    if (!commit()) return {"storage_error"};
    mark(Cut::before_effect);
    effect(record.command);
    mark(Cut::after_effect);
    auto when = WireTime{static_cast<std::uint32_t>(center_)};
    mark(Cut::before_result_commit);
    record.executed_at = when;
    if (!commit()) return {"unknown"};
    mark(Cut::after_result_commit);
    return {"execute", when};
}
} // namespace greenhouse_lora::experiment
