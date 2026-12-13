#pragma once

#include "frames.hpp"
#include <vector>

namespace greenhouse_lora::v1 {
struct Batch {
    Status status = Status::ok;
    bool timed_out = false;
    std::vector<std::string> frames;
};

class RxStream {
public:
    explicit RxStream(std::uint64_t gap = 4);
    [[nodiscard]] Batch feed(Tick now, std::string_view data = {});
    [[nodiscard]] std::size_t buffered() const noexcept { return buffer_.size(); }

private:
    void scan(Batch& batch, bool final);
    std::uint64_t gap_;
    Tick clock_{}, last_byte_{};
    std::string buffer_;
};
} // namespace greenhouse_lora::v1
