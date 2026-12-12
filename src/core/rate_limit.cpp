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

#include "core/rate_limit.hpp"

#include <algorithm>

namespace wolng {

TokenBucket::TokenBucket(double tokens_per_second, double capacity, SteadyTime now)
    : rate_(tokens_per_second), capacity_(capacity), tokens_(capacity), last_(now)
{
}

void TokenBucket::configure(double tokens_per_second, double capacity)
{
    rate_ = tokens_per_second;
    capacity_ = capacity;
    tokens_ = std::min(tokens_, capacity_);
}

void TokenBucket::refill(SteadyTime now)
{
    if (now > last_) {
        const double seconds = std::chrono::duration<double>(now - last_).count();
        tokens_ = std::min(capacity_, tokens_ + seconds * rate_);
        last_ = now;
    }
}

bool TokenBucket::has_token(SteadyTime now)
{
    refill(now);
    return tokens_ >= 1.0;
}

void TokenBucket::consume(SteadyTime now)
{
    refill(now);
    tokens_ = std::max(0.0, tokens_ - 1.0);
}

bool TokenBucket::take(SteadyTime now)
{
    if (!has_token(now)) {
        return false;
    }
    tokens_ -= 1.0;
    return true;
}

std::optional<std::uint64_t> TokenBucket::note_drop(SteadyTime now)
{
    ++dropped_;
    if (last_report_ && now - *last_report_ < std::chrono::minutes(1)) {
        return std::nullopt;
    }
    last_report_ = now;
    const auto count = dropped_;
    dropped_ = 0;
    return count;
}

KeyedBuckets::KeyedBuckets(double tokens_per_second, double capacity, std::size_t max_entries)
    : rate_(tokens_per_second), capacity_(capacity), max_entries_(max_entries)
{
}

void KeyedBuckets::configure(double tokens_per_second, double capacity)
{
    rate_ = tokens_per_second;
    capacity_ = capacity;
    for (auto& [key, item] : map_) {
        item.bucket.configure(rate_, capacity_);
    }
}

KeyedBuckets::Key KeyedBuckets::key_of(const IpAddress& ip)
{
    Key key{};
    key[0] = static_cast<std::uint8_t>(ip.family);
    const std::size_t n = ip.family == Family::v4 ? 4 : 8;
    std::copy_n(ip.bytes.begin(), n, key.begin() + 1);
    return key;
}

TokenBucket& KeyedBuckets::bucket(const IpAddress& sender, SteadyTime now)
{
    const Key key = key_of(sender);
    auto it = map_.find(key);
    if (it != map_.end()) {
        lru_.splice(lru_.begin(), lru_, it->second.lru);
        return it->second.bucket;
    }
    if (map_.size() >= max_entries_) {
        map_.erase(lru_.back());
        lru_.pop_back();
    }
    lru_.push_front(key);
    return map_.emplace(key, Item{TokenBucket(rate_, capacity_, now), lru_.begin()}).first->second.bucket;
}

} // namespace wolng
