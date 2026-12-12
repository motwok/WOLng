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

#include "core/keys.hpp"
#include "core/otp.hpp"
#include "core/packet.hpp"

#include <cstdint>
#include <functional>
#include <string_view>

namespace wolng {

struct VerifyResult {
    enum class Kind : std::uint8_t { accepted, discarded, ambiguous };
    Kind kind = Kind::discarded;
    Action action = Action::start;
    bool with_totp = false;
    int step_offset = 0;     // CHK-9
    std::string_view reason; // when discarded
    bool failure = false;    // counts as a failed attempt (CHK-6)
};

// CHK-4 and CHK-5 for a packet whose target has `grant` (nullptr: no entry, TGT-1). replayed runs between
// CHK-5.1 and CHK-5.2 (CHK-8).
VerifyResult verify_packet(const Packet& packet, const TargetGrant* grant, const KeyMap& keys, std::uint32_t window,
                           std::int64_t unix_time, const HmacSha1& hmac, const std::function<bool()>& replayed = {});

} // namespace wolng
