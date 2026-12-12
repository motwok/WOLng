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

#include "core/text.hpp"
#include "platform/platform.hpp"

#include <gtest/gtest.h>

using namespace wolng;

TEST(Text, Trim)
{
    EXPECT_EQ(trim("  a b \t\r\n\v\f"), "a b");
    EXPECT_EQ(trim(""), "");
    EXPECT_EQ(trim("   "), "");
}

TEST(Text, Case)
{
    EXPECT_EQ(to_lower("AbC-1"), "abc-1");
    EXPECT_EQ(to_upper("aBc-1"), "ABC-1");
    EXPECT_TRUE(iequals("Yes", "yES"));
    EXPECT_FALSE(iequals("yes", "ye"));
    EXPECT_FALSE(iequals("yes", "yet"));
}

TEST(Text, SplitJoin)
{
    EXPECT_EQ(split("a,b,,c", ','), (std::vector<std::string>{"a", "b", "", "c"}));
    EXPECT_EQ(split("", ','), (std::vector<std::string>{""}));
    EXPECT_EQ(join({"a", "b"}, ", "), "a, b");
    EXPECT_EQ(join({}, ", "), "");
    EXPECT_TRUE(starts_with("abc", "ab"));
    EXPECT_FALSE(starts_with("a", "ab"));
}

TEST(Text, ParseUint)
{
    EXPECT_EQ(parse_uint("0", 10), 0U);
    EXPECT_EQ(parse_uint("10", 10), 10U);
    EXPECT_EQ(parse_uint("18446744073709551615", UINT64_MAX), UINT64_MAX);
    EXPECT_FALSE(parse_uint("11", 10));
    EXPECT_FALSE(parse_uint("18446744073709551616", UINT64_MAX));
    EXPECT_FALSE(parse_uint("", 10));
    EXPECT_FALSE(parse_uint("-1", 10));
    EXPECT_FALSE(parse_uint(" 1", 10));
}

TEST(Text, ParseBool)
{
    for (const char* t : {"yes", "TRUE", "1"}) {
        EXPECT_EQ(parse_bool(t), true);
    }
    for (const char* f : {"No", "false", "0"}) {
        EXPECT_EQ(parse_bool(f), false);
    }
    EXPECT_FALSE(parse_bool("2"));
}

TEST(Text, HexByte)
{
    EXPECT_EQ(hex_byte(0x0F), "0F");
    EXPECT_EQ(hex_byte(0xA0), "A0");
}

TEST(Text, FormatUtc)
{
    EXPECT_EQ(format_utc(0), "1970-01-01T00:00:00Z");
    EXPECT_EQ(format_utc(951782400), "2000-02-29T00:00:00Z");
    EXPECT_EQ(format_utc(1796216523), "2026-12-02T13:02:03Z");
    EXPECT_EQ(format_utc(-1), "1969-12-31T23:59:59Z");
    EXPECT_EQ(format_utc(-62135596800), "0001-01-01T00:00:00Z");
}

TEST(Platform, MergeEnvironment)
{
    EXPECT_EQ(merge_environment({"A=1", "B=2", "=C:=x"}, {"B=3", "D=4"}),
              (std::vector<std::string>{"A=1", "=C:=x", "B=3", "D=4"}));
#if defined(_WIN32)
    EXPECT_EQ(merge_environment({"Path=a"}, {"PATH=b"}), (std::vector<std::string>{"PATH=b"}));
#else
    EXPECT_EQ(merge_environment({"Path=a"}, {"PATH=b"}), (std::vector<std::string>{"Path=a", "PATH=b"}));
#endif
}
