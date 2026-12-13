#include <greenhouse_lora/recovery.hpp>
#include <algorithm>
#include <cstdio>
#include <openssl/sha.h>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#include <stdexcept>
#include <utility>

namespace greenhouse_lora::experiment {
namespace {
constexpr std::uint64_t end32 = std::uint64_t{1} << 32;
constexpr std::size_t max_records = 4096;

void require(bool ok) {
    if (!ok) throw std::runtime_error("recovery state unavailable or inconsistent");
}

std::string digest(std::string_view data) {
    unsigned char hash[SHA256_DIGEST_LENGTH];
    require(SHA256(reinterpret_cast<const unsigned char*>(data.data()), data.size(), hash));
    return {reinterpret_cast<const char*>(hash), sizeof hash};
}

struct File {
    int fd;
    ~File() { if (fd >= 0) close(fd); }
};

std::string read_file(int dir, const char* name, std::size_t bound) {
    File file{openat(dir, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)};
    require(file.fd >= 0);
    std::string result;
    char block[4096];
    for (;;) {
        auto n = read(file.fd, block, sizeof block);
        require(n >= 0 && result.size() + n <= bound);
        if (!n) return result;
        result.append(block, n);
    }
}

bool replace(int dir, const char* name, std::string_view bytes, std::size_t limit) {
    File file{openat(dir, "stage", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600)};
    if (file.fd < 0) return false;
    while (!bytes.empty()) {
        if (!limit) return false;
        auto n = write(file.fd, bytes.data(), std::min(bytes.size(), limit));
        if (n <= 0) return false;
        bytes.remove_prefix(n);
        limit -= n;
    }
    if (fsync(file.fd) || close(std::exchange(file.fd, -1))) return false;
    return renameat(dir, "stage", dir, name) == 0 && fsync(dir) == 0;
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
    if (mode == Open::install) require(std::filesystem::create_directory(dir));
    File lock{open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW)};
    require(lock.fd >= 0 && flock(lock.fd, LOCK_EX | LOCK_NB) == 0);
    directory_ = lock.fd;
    if (mode == Open::resume) {
        auto data = read_file(directory_, "state", 256 + scope_.capacity * (8 + v1::max_length));
        anchor_ = read_file(directory_, "anchor", SHA256_DIGEST_LENGTH);
        require(anchor_ == digest(data));
        restore(data);
    } else require(mode == Open::install);
    auto next = successor(boot_);
    require(next.has_value());
    boot_ = *next;
    require(commit());
    lock.fd = -1;
}

Recovery::~Recovery() { close(directory_); }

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
        if (!anchor_.empty()) {
            auto prior = read_file(directory_, "state", 256 + scope_.capacity * (8 + v1::max_length));
            require(digest(prior) == anchor_ &&
                    read_file(directory_, "anchor", SHA256_DIGEST_LENGTH) == anchor_);
        }
        auto data = encode();
        auto hash = digest(data);
        if (!replace(directory_, "state", data, limit_) ||
            !replace(directory_, "anchor", hash, limit_)) return false;
        anchor_ = std::move(hash);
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
