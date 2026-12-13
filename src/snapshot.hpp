#pragma once
#include <filesystem>
#include <string>
#include <string_view>

namespace greenhouse_lora::detail {
// Shared Linux durability primitive. The owner supplies the format and latches failures.
class Snapshot final {
public:
    Snapshot(const std::filesystem::path&, bool install, std::size_t bound);
    ~Snapshot();
    Snapshot(const Snapshot&) = delete;
    Snapshot& operator=(const Snapshot&) = delete;
    std::string load();
    bool save(std::string_view data, std::size_t limit);
private:
    int directory_;
    std::size_t bound_;
    std::string anchor_;
};
}
