// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "core/otp.hpp"

#include <cstdint>
#include <span>

namespace wolng {

// HMAC-SHA1 of the system library (OTP-4); throws CryptoError on failure.
const HmacSha1& system_hmac();

// Random bytes of the system (KEY-1); throws CryptoError on failure.
void system_random(std::span<std::uint8_t> out);

} // namespace wolng
