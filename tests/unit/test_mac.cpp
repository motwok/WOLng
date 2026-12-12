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

#include "core/mac.hpp"

#include <gtest/gtest.h>

using namespace wolng;

TEST(Mac, ParsesAllNotations)
{
    const Mac expected{0xAA, 0xBB, 0xCC, 0x0D, 0xEE, 0xFF};
    for (const char* text :
         {"AA:BB:CC:0D:EE:FF", "aa-bb-cc-0d-ee-ff", "AABB.CC0D.EEFF", "aabbcc0deeff", "  AA:BB:CC:0D:EE:FF "}) {
        EXPECT_EQ(parse_mac(text), expected) << text;
    }
}

TEST(Mac, RejectsInvalid)
{
    for (const char* text : {"", "AA:BB:CC:DD:EE", "AA:BB:CC:DD:EE:GG", "AA-BB:CC-DD:EE-FF", "AA:BB-CC:DD:EE:FF",
                             "AABB:CCDD:EEFF", "AABBCCDDEEFG", "AABB.CCDD-EEFF", "AA.BB.CC.DD.EE.FF"}) {
        EXPECT_FALSE(parse_mac(text)) << text;
    }
}

TEST(Mac, Formats)
{
    const Mac mac{0x01, 0x23, 0x45, 0x67, 0x89, 0xAB};
    EXPECT_EQ(format_mac(mac), "01:23:45:67:89:AB");
    EXPECT_EQ(format_mac_dashes(mac), "01-23-45-67-89-AB");
}

TEST(Mac, Usable)
{
    EXPECT_FALSE(is_usable_mac({0, 0, 0, 0, 0, 0}));
    EXPECT_FALSE(is_usable_mac({0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}));
    EXPECT_TRUE(is_usable_mac({0, 0, 0, 0, 0, 1}));
    EXPECT_TRUE(is_usable_mac({0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFE}));
}
