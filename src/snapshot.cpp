#include "snapshot.hpp"
#include <algorithm>
#include <cstdio>
#include <openssl/sha.h>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#include <stdexcept>
#include <utility>

namespace greenhouse_lora::detail {
namespace {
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

}

Snapshot::Snapshot(const std::filesystem::path& dir, bool install, std::size_t bound)
    : bound_(bound) {
    if (install) require(std::filesystem::create_directory(dir));
    File lock{open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW)};
    require(lock.fd >= 0 && flock(lock.fd, LOCK_EX | LOCK_NB) == 0);
    directory_ = std::exchange(lock.fd, -1);
}

Snapshot::~Snapshot() { close(directory_); }

std::string Snapshot::load() {
    auto data = read_file(directory_, "state", bound_);
    anchor_ = read_file(directory_, "anchor", SHA256_DIGEST_LENGTH);
    require(anchor_ == digest(data));
    return data;
}

bool Snapshot::save(std::string_view data, std::size_t limit) {
    if (data.size() > bound_) return false;
    try {
        if (!anchor_.empty()) {
            auto prior = read_file(directory_, "state", bound_);
            require(digest(prior) == anchor_ &&
                    read_file(directory_, "anchor", SHA256_DIGEST_LENGTH) == anchor_);
        }
        auto hash = digest(data);
        if (!replace(directory_, "state", data, limit) ||
            !replace(directory_, "anchor", hash, limit)) return false;
        anchor_ = std::move(hash);
        return true;
    } catch (const std::runtime_error&) {
        return false;
    }
}
} // namespace greenhouse_lora::detail
