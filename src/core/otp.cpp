// SPDX-License-Identifier: AGPL-3.0-or-later
#include "core/otp.hpp"

#include <array>

namespace wolng {

namespace {

constexpr std::array<std::string_view, action_count> action_names = {
    "start", "shutdown", "stop", "reset", "restart", "shutdown-now", "update",
};

} // namespace

std::string_view action_name(Action action)
{
    return action_names[static_cast<std::size_t>(action)];
}

std::optional<Action> parse_action(std::string_view name)
{
    for (std::size_t i = 0; i < action_names.size(); ++i) {
        if (action_names[i] == name) {
            return static_cast<Action>(i);
        }
    }
    return std::nullopt;
}

std::uint64_t time_step(std::int64_t unix_time)
{
    std::int64_t step = unix_time / time_step_seconds;
    if (unix_time % time_step_seconds < 0) {
        --step;
    }
    return static_cast<std::uint64_t>(step);
}

std::uint32_t hotp(const HmacSha1& hmac, std::span<const std::uint8_t> key, std::uint64_t counter)
{
    std::array<std::uint8_t, 8> message{};
    for (int i = 7; i >= 0; --i) {
        message[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(counter & 0xFF);
        counter >>= 8;
    }
    const Sha1Digest digest = hmac.compute(key, message);
    const std::size_t offset = digest[19] & 0x0F;
    const std::uint32_t binary = ((std::uint32_t{digest[offset]} & 0x7F) << 24) |
                                 (std::uint32_t{digest[offset + 1]} << 16) | (std::uint32_t{digest[offset + 2]} << 8) |
                                 digest[offset + 3];
    return binary % 1000000;
}

std::uint32_t action_code(const HmacSha1& hmac, std::span<const std::uint8_t> key, std::uint64_t step, Action action)
{
    return hotp(hmac, key, step ^ (std::uint64_t{static_cast<std::uint8_t>(action)} << 56));
}

std::uint32_t constant_time_equal(std::uint32_t a, std::uint32_t b)
{
    const std::uint32_t diff = a ^ b;
    return 1U ^ ((diff | (0U - diff)) >> 31);
}

} // namespace wolng
