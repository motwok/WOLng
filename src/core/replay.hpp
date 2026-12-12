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
