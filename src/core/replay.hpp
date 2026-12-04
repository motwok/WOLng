// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "core/packet.hpp"
#include "core/rate_limit.hpp"

#include <chrono>
#include <cstdint>
#include <map>
#include <tuple>

namespace wolng {

// (2w+1)*30 s: as long as a code of window w can match.
std::chrono::seconds code_lifetime(std::uint32_t window);

// Replay protection (CHK-8): accepted (MAC, key id, code) and the window after the start of the service.
class ReplayGuard {
public:
    // Packets with a password are refused until now + length (CHK-8.3).
    void start(SteadyTime now, std::chrono::seconds length);
    bool starting(SteadyTime now) const { return now < blocked_until_; }
    // CHK-8.2
    bool seen(const Packet& packet, SteadyTime now);
    // A packet passed CHK-5 (CHK-8.1).
    void remember(const Packet& packet, SteadyTime now, std::uint32_t window);
    std::size_t size() const { return seen_.size(); }

private:
    using Key = std::tuple<Mac, std::uint32_t, std::uint32_t>;

    SteadyTime blocked_until_{};
    std::map<Key, SteadyTime> seen_;
};

} // namespace wolng
