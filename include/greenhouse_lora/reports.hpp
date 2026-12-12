#pragma once

#include "routing.hpp"
#include <cstdint>
#include <optional>
#include <vector>

namespace greenhouse_lora {
struct Retry {
    std::uint16_t max_retries = 0;
    std::uint32_t delay = 0, jitter = 0, seed = 0;
    std::uint64_t backoff(const NodeId& node, std::uint32_t id, unsigned retry) const;
};

struct ReportLimits {
    std::size_t capacity;
    std::uint32_t wait, slot = 0, index = 0, nodes = 1;
};

struct Report {
    std::uint32_t id;
    std::uint32_t duration; // Combined serial and air service time.
};

struct ReportState {
    std::uint32_t id;
    Tick ready;
    bool saved;
    unsigned attempts; // Completed attempts only.
    std::string_view result; // Static literal.
    bool in_service = false;
};

struct Dispatch {
    std::uint32_t id;
    Tick end;
    Notice path;
};

struct ReportBatch {
    Status status = Status::ok;
    std::vector<ReportState> finished;
    std::optional<Dispatch> started;
};

class ReportQueue {
public:
    ReportQueue(NodeId node, ReportLimits limits, Retry retry = {});
    // Call on arrivals, path changes, deadlines and service completions.
    // delivered applies to the previous flight ending now, before route changes.
    [[nodiscard]] ReportBatch step(Tick now, const Notice& path,
                                   std::vector<Report> arrivals = {}, bool busy = false,
                                   bool delivered = true);
    std::size_t size() const noexcept { return waiting_.size() + flight_.has_value(); }
    std::size_t peak() const noexcept { return peak_; }
    std::vector<ReportState> pending() const;
private:
    struct Item {
        ReportState state;
        std::uint32_t duration;
        Tick deadline, eligible;
    };
    struct Flight {
        Item item;
        Dispatch dispatch;
        bool changed = false;
        bool interrupted = false;
    };
    NodeId node_;
    ReportLimits limits_;
    Retry retry_;
    std::optional<Tick> now_;
    std::vector<Item> waiting_;
    std::optional<Flight> flight_;
    std::size_t peak_ = 0;

    ReportBatch process(Tick now, const Notice& path, const std::vector<Report>& arrivals,
                        bool busy, bool delivered);
};
} // namespace greenhouse_lora
