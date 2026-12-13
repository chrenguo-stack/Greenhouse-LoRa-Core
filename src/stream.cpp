#include <greenhouse_lora/stream.hpp>
#include <stdexcept>

namespace greenhouse_lora::v1 {
RxStream::RxStream(std::uint64_t gap) : gap_(gap) {
    if (!gap) throw std::invalid_argument("zero receive gap");
}

Batch RxStream::feed(Tick now, std::string_view data) {
    Batch batch;
    if (now < clock_) {
        batch.status = Status::invalid_argument;
        return batch;
    }
    clock_ = now;
    const auto age = static_cast<std::uint64_t>(now) - static_cast<std::uint64_t>(last_byte_);
    if (!buffer_.empty() && age >= gap_) {
        batch.timed_out = true;
        scan(batch, true);
    }
    if (!data.empty()) last_byte_ = now;
    for (char byte : data) {
        buffer_.push_back(byte);
        scan(batch, false);
    }
    return batch;
}

void RxStream::scan(Batch& batch, bool final) {
    while (!buffer_.empty()) {
        const auto pos = buffer_.find("GL");
        if (pos == std::string::npos) {
            const bool keep = !final && buffer_.back() == 'G';
            buffer_.erase(0, buffer_.size() - (keep ? 1 : 0));
            return;
        }
        buffer_.erase(0, pos);
        if (buffer_.size() < 16) {
            if (final) buffer_.clear();
            return;
        }
        const auto length = static_cast<unsigned char>(buffer_[5]);
        if (buffer_[2] == 1 && (buffer_[3] == 1 || buffer_[3] == 2) &&
            buffer_[4] == 0 && length >= min_length && length <= max_length) {
            if (buffer_.size() < length) {
                if (!final) return;
            } else {
                Frame frame;
                auto candidate = std::string_view(buffer_).substr(0, length);
                if (decode(candidate, frame) == Result::ok) {
                    batch.frames.emplace_back(candidate);
                    buffer_.erase(0, length);
                    continue;
                }
            }
        }
        // A false length can overlap a valid frame. Retry from the next byte.
        buffer_.erase(0, 1);
    }
}
} // namespace greenhouse_lora::v1
