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

#include "core/verify.hpp"
#include "platform/crypto.hpp"

#include <gtest/gtest.h>

using namespace wolng;

namespace {

constexpr std::int64_t now = 1700000000;
const Mac mac{0x02, 0, 0, 0, 0, 1};

KeyMap keys()
{
    KeyMap k;
    k[7].secret = *parse_secret("GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ");
    return k;
}

Packet packet_for(Action a, std::int64_t t, std::uint32_t keyid = 7)
{
    const auto k = keys();
    return Packet{mac, Password{keyid, action_code(system_hmac(), k.at(7).secret.bytes(), time_step(t), a)}};
}

// HMAC whose digest makes every code equal (offset 0, value 0).
class ZeroHmac : public HmacSha1 {
public:
    Sha1Digest compute(std::span<const std::uint8_t>, std::span<const std::uint8_t>) const override { return {}; }
};

// Shows that no code is computed.
class ThrowingHmac : public HmacSha1 {
public:
    Sha1Digest compute(std::span<const std::uint8_t>, std::span<const std::uint8_t>) const override
    {
        throw CryptoError("computed");
    }
};

} // namespace

TEST(Verify, PlainPacket)
{
    const Packet p{mac, std::nullopt};
    TargetGrant g;
    auto r = verify_packet(p, &g, keys(), 1, now, system_hmac());
    EXPECT_EQ(r.kind, VerifyResult::Kind::discarded);
    EXPECT_EQ(r.reason, "totp_required");
    EXPECT_FALSE(r.failure);
    EXPECT_EQ(verify_packet(p, nullptr, keys(), 1, now, system_hmac()).reason, "totp_required");

    g.start_without_totp = true;
    r = verify_packet(p, &g, keys(), 1, now, system_hmac());
    EXPECT_EQ(r.kind, VerifyResult::Kind::accepted);
    EXPECT_EQ(r.action, Action::start);
    EXPECT_FALSE(r.with_totp);
}

TEST(Verify, KeyChecks)
{
    TargetGrant g{{7}, false};
    auto r = verify_packet(packet_for(Action::start, now, 8), &g, keys(), 1, now, system_hmac());
    EXPECT_EQ(r.reason, "unknown_key");
    EXPECT_TRUE(r.failure);
    TargetGrant other{{8}, true};
    r = verify_packet(packet_for(Action::start, now), &other, keys(), 1, now, system_hmac());
    EXPECT_EQ(r.reason, "key_not_granted");
    EXPECT_TRUE(r.failure);
    r = verify_packet(packet_for(Action::start, now), nullptr, keys(), 1, now, system_hmac());
    EXPECT_EQ(r.reason, "key_not_granted");
}

TEST(Verify, AcceptsEveryActionInWindow)
{
    TargetGrant g{{7}, false};
    for (int a = 0; a < action_count; ++a) {
        for (int d = -1; d <= 1; ++d) {
            const auto r =
                verify_packet(packet_for(static_cast<Action>(a), now + 30 * d), &g, keys(), 1, now, system_hmac());
            ASSERT_EQ(r.kind, VerifyResult::Kind::accepted) << a << " " << d;
            EXPECT_EQ(r.action, static_cast<Action>(a));
            EXPECT_EQ(r.step_offset, d);
            EXPECT_TRUE(r.with_totp);
        }
    }
}

TEST(Verify, RejectsOutsideWindow)
{
    TargetGrant g{{7}, false};
    auto r = verify_packet(packet_for(Action::stop, now + 60), &g, keys(), 1, now, system_hmac());
    EXPECT_EQ(r.reason, "code_invalid");
    EXPECT_TRUE(r.failure);
    r = verify_packet(packet_for(Action::stop, now + 60), &g, keys(), 0, now + 60, system_hmac());
    EXPECT_EQ(r.kind, VerifyResult::Kind::accepted);
}

TEST(Verify, Ambiguous)
{
    TargetGrant g{{7}, false};
    const Packet p{mac, Password{7, 0}};
    const auto r = verify_packet(p, &g, keys(), 1, now, ZeroHmac());
    EXPECT_EQ(r.kind, VerifyResult::Kind::ambiguous);
    EXPECT_FALSE(r.failure);
}

TEST(Verify, ReplayedBeforeCodes)
{
    TargetGrant g{{7}, false};
    int asked = 0;
    const auto replayed = [&asked] {
        ++asked;
        return true;
    };
    auto r = verify_packet(packet_for(Action::stop, now, 8), &g, keys(), 1, now, system_hmac(), replayed);
    EXPECT_EQ(r.reason, "unknown_key");
    EXPECT_EQ(asked, 0);
    r = verify_packet(packet_for(Action::stop, now), &g, keys(), 1, now, ThrowingHmac(), replayed);
    EXPECT_EQ(r.kind, VerifyResult::Kind::discarded);
    EXPECT_EQ(r.reason, "replayed");
    EXPECT_FALSE(r.failure);
    EXPECT_EQ(asked, 1);
    r = verify_packet(packet_for(Action::stop, now), &g, keys(), 1, now, system_hmac(), [] { return false; });
    EXPECT_EQ(r.kind, VerifyResult::Kind::accepted);
}
