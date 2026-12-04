// SPDX-License-Identifier: AGPL-3.0-or-later
#include "core/verify.hpp"

#include <array>
#include <cstdlib>

namespace wolng {

VerifyResult verify_packet(const Packet& packet, const TargetGrant* grant, const KeyMap& keys, std::uint32_t window,
                           std::int64_t unix_time, const HmacSha1& hmac, const std::function<bool()>& replayed)
{
    VerifyResult r;
    if (!packet.password) {
        if (grant != nullptr && grant->start_without_totp) {
            r.kind = VerifyResult::Kind::accepted;
            return r;
        }
        r.reason = "totp_required";
        return r;
    }
    const auto& pw = *packet.password;
    const auto key = keys.find(pw.keyid);
    if (key == keys.end()) {
        r.reason = "unknown_key";
        r.failure = true;
        return r;
    }
    if (grant == nullptr || !grant->allows(pw.keyid)) {
        r.reason = "key_not_granted";
        r.failure = true;
        return r;
    }
    if (replayed && replayed()) {
        r.reason = "replayed";
        return r;
    }

    // All 6 * (2w + 1) codes are computed and compared without an early exit.
    const std::uint64_t step = time_step(unix_time);
    const int w = static_cast<int>(window);
    std::array<std::uint32_t, action_count> matched{};
    std::array<int, action_count> offset{};
    for (int a = 0; a < action_count; ++a) {
        int best = w + 1;
        for (int d = -w; d <= w; ++d) {
            const auto code = action_code(hmac, key->second.secret.bytes(), step + static_cast<std::uint64_t>(d),
                                          static_cast<Action>(a));
            const std::uint32_t eq = constant_time_equal(code, pw.code);
            matched[static_cast<std::size_t>(a)] |= eq;
            if (eq != 0 && std::abs(d) < std::abs(best)) {
                best = d;
            }
        }
        offset[static_cast<std::size_t>(a)] = best;
    }

    int count = 0;
    for (int a = 0; a < action_count; ++a) {
        if (matched[static_cast<std::size_t>(a)] != 0) {
            ++count;
            r.action = static_cast<Action>(a);
            r.step_offset = offset[static_cast<std::size_t>(a)];
        }
    }
    r.with_totp = true;
    if (count == 0) {
        r.reason = "code_invalid";
        r.failure = true;
        return r;
    }
    if (count > 1) {
        r.kind = VerifyResult::Kind::ambiguous;
        return r;
    }
    r.kind = VerifyResult::Kind::accepted;
    return r;
}

} // namespace wolng
