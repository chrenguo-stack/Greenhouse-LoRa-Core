#include <greenhouse_lora/reports.hpp>
#include <greenhouse_lora/clock.hpp>
#include <openssl/sha.h>
#include <algorithm>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace greenhouse_lora {
std::uint64_t Retry::backoff(const NodeId& node, std::uint32_t id, unsigned retry) const {
    if (!retry) return 0;
    if (!jitter) return delay;
    const auto key = std::to_string(seed) + ":" + std::to_string(id) + ":" +
                     std::to_string(retry) + ":" + node.value;
    unsigned char digest[SHA256_DIGEST_LENGTH];
    if (!SHA256(reinterpret_cast<const unsigned char*>(key.data()), key.size(), digest))
        throw std::runtime_error("SHA-256 unavailable");
    std::uint64_t offset = 0;
    for (auto byte : digest) offset = (offset * 256 + byte) % (std::uint64_t(jitter) + 1);
    return delay + offset;
}

ReportQueue::ReportQueue(NodeId node, ReportLimits limits, Retry retry)
    : node_(std::move(node)), limits_(limits), retry_(retry) {
    if (node_.value.empty() || !limits.capacity || !limits.wait || limits.index >= limits.nodes)
        throw std::invalid_argument("invalid report queue");
}

std::vector<ReportState> ReportQueue::pending() const {
    std::vector<ReportState> rows;
    if (flight_) {
        rows.push_back(flight_->item.state);
        rows.back().in_service = true;
    }
    for (const auto& item : waiting_) rows.push_back(item.state);
    return rows;
}

ReportBatch ReportQueue::step(Tick now, const Notice& path, std::vector<Report> arrivals,
                              bool busy, bool delivered) {
    if ((now_ && now <= *now_) || path.node.value != node_.value ||
        (flight_ && now > flight_->dispatch.end))
        return {Status::invalid_argument, {}, {}};
    std::sort(arrivals.begin(), arrivals.end(), [](Report a, Report b) { return a.id < b.id; });
    std::optional<std::uint32_t> previous;
    for (auto report : arrivals) {
        if (!report.duration || previous == report.id ||
            (flight_ && flight_->item.state.id == report.id) ||
            std::any_of(waiting_.begin(), waiting_.end(),
                        [&](const Item& item) { return item.state.id == report.id; }))
            return {Status::invalid_argument, {}, {}};
        previous = report.id;
    }
    // A failed tick must not consume the in-flight item or partially admit a batch.
    auto staged = *this;
    auto batch = staged.process(now, path, arrivals, busy, delivered);
    if (batch.status == Status::ok) *this = std::move(staged);
    return batch;
}

ReportBatch ReportQueue::process(Tick now, const Notice& path, const std::vector<Report>& arrivals,
                                 bool busy, bool delivered) {
    now_ = now;
    ReportBatch batch;
    auto finish = [&](ReportState row, std::string_view result) {
        row.result = result;
        batch.finished.push_back(row);
    };
    if (flight_ && now == flight_->dispatch.end) {
        auto item = flight_->item;
        ++item.state.attempts;
        if (delivered && !flight_->changed) {
            finish(item.state, "delivered");
        } else if (item.state.attempts > retry_.max_retries) {
            finish(item.state, "radio_failed");
        } else {
            item.state.saved |= flight_->interrupted;
            const auto delay = retry_.backoff(node_, item.state.id, item.state.attempts);
            if (checked_add(now, delay, item.eligible) != Status::ok)
                return {Status::overflow, {}, {}};
            auto pos = std::lower_bound(waiting_.begin(), waiting_.end(), item,
                [](const Item& a, const Item& b) {
                    return std::tie(a.state.ready, a.state.id) < std::tie(b.state.ready, b.state.id);
                });
            waiting_.insert(pos, item);
        }
        flight_.reset();
    }
    if (flight_) {
        const auto& original = flight_->dispatch.path;
        if (!path.gateway || path.boot != original.boot || path.version != original.version ||
            path.gateway->value != original.gateway->value) flight_->changed = true;
        if (!path.gateway) flight_->interrupted = true;
    }
    for (auto it = waiting_.begin(); it != waiting_.end();) {
        if (now >= it->deadline) {
            finish(it->state, "timeout");
            it = waiting_.erase(it);
        } else {
            if (!path.gateway) it->state.saved = true;
            ++it;
        }
    }

    auto saved = [](const Item& item) { return item.state.saved; };
    for (auto report : arrivals) {
        ReportState row{report.id, now, !path.gateway, 0, "pending"};
        if (size() == limits_.capacity) {
            auto victim = std::find_if(waiting_.begin(), waiting_.end(), saved);
            if (victim == waiting_.end()) {
                row.saved = false;
                finish(row, "full");
                continue;
            }
            finish(victim->state, "replaced");
            waiting_.erase(victim);
        }
        Tick deadline;
        if (checked_add(now, limits_.wait, deadline) != Status::ok)
            return {Status::overflow, {}, {}};
        waiting_.push_back({row, report.duration, deadline, now});
        peak_ = std::max(peak_, size());
    }
    if (busy || !path.gateway || flight_ || waiting_.empty()) return batch;
    auto next = std::find_if_not(waiting_.begin(), waiting_.end(), saved);
    if (next == waiting_.end()) {
        if (limits_.slot && (std::uint64_t(now) % limits_.slot ||
            (std::uint64_t(now) / limits_.slot) % limits_.nodes != limits_.index))
            return batch;
        next = waiting_.begin();
    }
    if (next->eligible > now) return batch;
    Tick end;
    if (checked_add(now, next->duration, end) != Status::ok) return {Status::overflow, {}, {}};
    batch.started = Dispatch{next->state.id, end, path};
    flight_ = Flight{*next, *batch.started};
    waiting_.erase(next);
    return batch;
}
} // namespace greenhouse_lora
