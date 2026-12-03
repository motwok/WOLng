// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "core/keys.hpp"
#include "core/otp.hpp"
#include "core/packet.hpp"

#include <cstdint>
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

// CHK-4 and CHK-5 for a packet whose target has `grant` (nullptr: no entry, TGT-1).
VerifyResult verify_packet(const Packet& packet, const TargetGrant* grant, const KeyMap& keys, std::uint32_t window,
                           std::int64_t unix_time, const HmacSha1& hmac);

} // namespace wolng
