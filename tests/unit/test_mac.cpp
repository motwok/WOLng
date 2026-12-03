// SPDX-License-Identifier: AGPL-3.0-or-later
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
