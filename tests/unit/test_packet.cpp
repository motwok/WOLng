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

#include "core/packet.hpp"

#include <gtest/gtest.h>

using namespace wolng;

namespace {

const Mac mac{0x52, 0x54, 0x00, 0x12, 0x34, 0x56};

} // namespace

TEST(Packet, RoundTripPlain)
{
    const auto data = build_packet(Packet{mac, std::nullopt});
    ASSERT_EQ(data.size(), packet_size_plain);
    const auto parsed = parse_packet(data);
    ASSERT_TRUE(parsed.packet);
    EXPECT_EQ(parsed.packet->mac, mac);
    EXPECT_FALSE(parsed.packet->password);
}

TEST(Packet, RoundTripPassword)
{
    const Packet p{mac, Password{0xABCDEF, 999999}};
    const auto data = build_packet(p);
    ASSERT_EQ(data.size(), packet_size_password);
    EXPECT_EQ(data[102], 0xAB);
    EXPECT_EQ(data[104], 0xEF);
    const auto parsed = parse_packet(data);
    ASSERT_TRUE(parsed.packet);
    EXPECT_EQ(*parsed.packet, p);
}

TEST(Packet, Rejects)
{
    auto plain = build_packet(Packet{mac, std::nullopt});
    EXPECT_EQ(parse_packet(std::vector<std::uint8_t>(101, 0xFF)).reason, "bad_length");
    EXPECT_EQ(parse_packet(std::vector<std::uint8_t>(103, 0xFF)).reason, "bad_length");

    auto bad_sync = plain;
    bad_sync[5] = 0xFE;
    EXPECT_EQ(parse_packet(bad_sync).reason, "bad_sync");

    auto bad_repeat = plain;
    bad_repeat[101] ^= 1;
    EXPECT_EQ(parse_packet(bad_repeat).reason, "bad_mac_repeat");

    EXPECT_EQ(parse_packet(build_packet(Packet{Mac{}, std::nullopt})).reason, "bad_mac");
    EXPECT_EQ(parse_packet(build_packet(Packet{Mac{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, std::nullopt})).reason,
              "bad_mac");

    const auto bad_keyid = parse_packet(build_packet(Packet{mac, Password{0, 1}}));
    EXPECT_EQ(bad_keyid.reason, "bad_keyid");
    ASSERT_TRUE(bad_keyid.packet);
    EXPECT_EQ(bad_keyid.packet->mac, mac);
    EXPECT_FALSE(bad_keyid.packet->password);
    EXPECT_FALSE(bad_keyid.valid());
    EXPECT_EQ(parse_packet(build_packet(Packet{mac, Password{1, 1000000}})).reason, "bad_code");
    EXPECT_TRUE(parse_packet(plain).valid());
    EXPECT_FALSE(parse_packet(bad_sync).valid());
}
