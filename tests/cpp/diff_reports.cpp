// Independent SIM-11 host channel. Only the input schedule is shared with Python.
#include <greenhouse_lora/reports.hpp>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

using namespace greenhouse_lora;
using Key = std::pair<unsigned, unsigned>; // node index, message id

struct Air {
    unsigned start, end;
    bool collision = false;
};

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    unsigned nodes, until, capacity, wait, slot, seed, retries, delay, jitter, count;
    if (!(std::cin >> nodes >> until >> capacity >> wait >> slot >> seed >> retries >> delay >> jitter >> count))
        return 1;
    std::vector<ReportQueue> queues;
    std::vector<Notice> paths;
    std::map<Key, std::vector<Air>> history;
    std::map<Key, unsigned> uart;
    std::map<unsigned, Air*> active;
    std::set<std::pair<unsigned, unsigned>> events;
    std::map<std::pair<unsigned, unsigned>, std::vector<Report>> arrivals;
    std::map<unsigned, bool> changes;
    for (unsigned i = 0; i < nodes; ++i) {
        NodeId node;
        std::cin >> node.value;
        queues.emplace_back(node, ReportLimits{capacity, wait, slot, i, nodes},
                            Retry{static_cast<std::uint16_t>(retries), delay, jitter, seed});
        paths.push_back({node, BootId{1}, PathVersion{0}, {}});
        events.emplace(until, i);
    }
    for (unsigned j = 0; j < count; ++j) {
        unsigned t;
        bool online;
        std::cin >> t >> online;
        changes[t] = online;
        for (unsigned i = 0; i < nodes; ++i) events.emplace(t, i);
    }
    unsigned t, i, id, serial, air;
    while (std::cin >> t >> i >> id >> serial >> air) {
        arrivals[{t, i}].push_back({id, serial + air});
        uart[{i, id}] = serial;
        events.emplace(t, i);
        if (t + wait <= until) events.emplace(t + wait, i);
    }
    while (!events.empty()) {
        const auto event = *events.begin();
        events.erase(events.begin());
        const auto [now, index] = event;
        auto& q = queues.at(index);
        auto& path = paths.at(index);
        if (changes.count(now)) {
            path.version = PathVersion{std::uint64_t(path.version) + 1};
            path.gateway = changes.at(now) ? std::optional<GatewayId>{{"A"}} : std::nullopt;
        }
        bool delivered = true;
        if (active.count(index) && active.at(index)->end == now) {
            delivered = !active.at(index)->collision;
            active.erase(index);
        }
        std::vector<Report> input;
        if (auto it = arrivals.find(event); it != arrivals.end()) input = std::move(it->second);
        auto batch = q.step(Tick{now}, path, std::move(input), now == until, delivered);
        if (batch.status != Status::ok || q.size() > capacity)
            throw std::runtime_error("queue failure at " + std::to_string(now));
        if (batch.started) {
            const Key key{index, batch.started->id};
            const auto end = static_cast<unsigned>(batch.started->end);
            auto& attempts = history[key];
            attempts.push_back({now + uart.at(key), end});
            auto& flight = attempts.back();
            for (auto [other, peer] : active) {
                if (flight.start < peer->end && peer->start < flight.end)
                    flight.collision = peer->collision = true;
            }
            active[index] = &flight;
            if (end <= until) events.emplace(end, index);
        } else if (q.size() && !active.count(index) && path.gateway && now < until) {
            // Poll independently of the Python scheduler's computed retry wakeups.
            events.emplace(now + 1, index);
        }
        if (now == until) {
            for (auto row : q.pending()) batch.finished.push_back(row);
            std::cout << "peak " << index << ' ' << q.peak() << '\n';
        }
        for (auto row : batch.finished) {
            std::cout << index << ' ' << row.id << ' ' << row.result << ' ' << now
                      << ' ' << row.saved << ' ' << row.in_service << ' ' << row.attempts;
            for (auto a : history[{index, row.id}])
                if (a.end <= now) std::cout << ' ' << a.start << ':' << a.end << ':' << a.collision;
            std::cout << '\n';
        }
    }
}
