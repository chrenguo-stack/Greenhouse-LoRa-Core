#pragma once

namespace greenhouse_lora {
enum class Status {
    ok, invalid_argument, overflow, not_found, already_exists, conflict, full, storage_error
};
} // namespace greenhouse_lora
