// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>

namespace wolng {

using Sha1Digest = std::array<std::uint8_t, 20>;

// Thrown by a crypto provider when the system library fails.
class CryptoError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// HMAC-SHA1 from the system crypto library (OTP-4).
class HmacSha1 {
public:
    virtual ~HmacSha1() = default;
    virtual Sha1Digest compute(std::span<const std::uint8_t> key, std::span<const std::uint8_t> message) const = 0;
};

enum class Action : std::uint8_t {
    start = 0,
    shutdown = 1,
    stop = 2,
    reset = 3,
    restart = 4,
    shutdown_now = 5,
    update = 6, // UPD, E-90
};

inline constexpr int action_count = 7;
inline constexpr std::int64_t time_step_seconds = 30;

std::string_view action_name(Action action);
std::optional<Action> parse_action(std::string_view name);

// floor(unix_time / 30)
std::uint64_t time_step(std::int64_t unix_time);

// RFC 4226 HOTP, 6 digits.
std::uint32_t hotp(const HmacSha1& hmac, std::span<const std::uint8_t> key, std::uint64_t counter);

// OTP-1: HOTP(K, C xor (A << 56)) mod 10^6.
std::uint32_t action_code(const HmacSha1& hmac, std::span<const std::uint8_t> key, std::uint64_t step, Action action);

// 1 if equal, 0 otherwise, without data-dependent branches.
std::uint32_t constant_time_equal(std::uint32_t a, std::uint32_t b);

} // namespace wolng
