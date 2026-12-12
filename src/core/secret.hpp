/*
 * Copyright (c) Emmo "mo2000" Emminghaus, mo2000 at mo2000 dot de
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Affero General Public License as published
 * by the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Affero General Public License for more details.
 *
 * You should have received a copy of the GNU Affero General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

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
