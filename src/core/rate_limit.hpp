// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "core/net.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <list>
#include <map>
#include <optional>

namespace wolng {

using SteadyTime = std::chrono::steady_clock::time_point;

// Token bucket filled from the elapsed time on access, without a timer (CHK-6, RL-8).
class TokenBucket {
public:
    TokenBucket(double tokens_per_second, double capacity, SteadyTime now);

    void configure(double tokens_per_second, double capacity);
    bool has_token(SteadyTime now);
    void consume(SteadyTime now);
    // has_token, then consume
    bool take(SteadyTime now);

    // Counts a dropped packet; returns the count since the last report when a report is due
    // (at most once per minute).
    std::optional<std::uint64_t> note_drop(SteadyTime now);

private:
    void refill(SteadyTime now);

    double rate_;
    double capacity_;
    double tokens_;
    SteadyTime last_;
    std::uint64_t dropped_ = 0;
    std::optional<SteadyTime> last_report_;
};

// One bucket per sender address (IPv6 per /64), at most `max_entries`, least recently used replaced.
class KeyedBuckets {
public:
    KeyedBuckets(double tokens_per_second, double capacity, std::size_t max_entries = 4096);

    void configure(double tokens_per_second, double capacity);
    TokenBucket& bucket(const IpAddress& sender, SteadyTime now);
    std::size_t size() const { return map_.size(); }

private:
    using Key = std::array<std::uint8_t, 17>;
    struct Item {
        TokenBucket bucket;
        std::list<Key>::iterator lru;
    };

    static Key key_of(const IpAddress& ip);

    double rate_;
    double capacity_;
    std::size_t max_entries_;
    std::list<Key> lru_;
    std::map<Key, Item> map_;
};

} // namespace wolng
