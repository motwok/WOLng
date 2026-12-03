// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace wolng {

// SecureZeroMemory / explicit_bzero / memset_s (SEC-3).
void secure_zero(void* data, std::size_t size);

// Key bytes that are overwritten when released.
class Secret {
public:
    Secret() = default;
    explicit Secret(std::vector<std::uint8_t> bytes) : bytes_(std::move(bytes)) {}
    Secret(const Secret& other) : bytes_(other.bytes_) {}
    Secret(Secret&& other) noexcept : bytes_(std::move(other.bytes_)) {}
    Secret& operator=(const Secret& other)
    {
        if (this != &other) {
            clear();
            bytes_ = other.bytes_;
        }
        return *this;
    }
    Secret& operator=(Secret&& other) noexcept
    {
        if (this != &other) {
            clear();
            bytes_ = std::move(other.bytes_);
        }
        return *this;
    }
    ~Secret() { clear(); }

    void clear()
    {
        secure_zero(bytes_.data(), bytes_.size());
        bytes_.clear();
    }

    std::span<const std::uint8_t> bytes() const { return bytes_; }
    bool empty() const { return bytes_.empty(); }
    bool operator==(const Secret& other) const { return bytes_ == other.bytes_; }

private:
    std::vector<std::uint8_t> bytes_;
};

} // namespace wolng
