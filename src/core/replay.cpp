// SPDX-License-Identifier: AGPL-3.0-or-later
#include "core/replay.hpp"

#include <iterator>

namespace wolng {

std::chrono::seconds code_lifetime(std::uint32_t window)
{
    return std::chrono::seconds((2 * static_cast<std::int64_t>(window) + 1) * 30);
}

void ReplayGuard::start(SteadyTime now, std::chrono::seconds length)
{
    blocked_until_ = now + length;
    seen_.clear();
}

bool ReplayGuard::seen(const Packet& packet, SteadyTime now)
{
    for (auto it = seen_.begin(); it != seen_.end();) {
        it = it->second <= now ? seen_.erase(it) : std::next(it);
    }
    const auto& pw = *packet.password;
    return seen_.count(Key{packet.mac, pw.keyid, pw.code}) != 0;
}

void ReplayGuard::remember(const Packet& packet, SteadyTime now, std::uint32_t window)
{
    const auto& pw = *packet.password;
    seen_[Key{packet.mac, pw.keyid, pw.code}] = now + code_lifetime(window);
}

} // namespace wolng
