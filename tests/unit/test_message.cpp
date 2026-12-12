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

#include "core/message.hpp"

#include <gtest/gtest.h>

using namespace wolng;

namespace {

class GermanOnlyOne : public Translator {
public:
    std::optional<std::string> lookup(std::string_view id) const override
    {
        if (id == "err_key_bad_base32") {
            return std::string("Kein Base32 ({1})");
        }
        return std::nullopt;
    }
};

} // namespace

TEST(Message, FormatText)
{
    EXPECT_EQ(format_text("{1} and {2}", {"a", "b"}), "a and b");
    EXPECT_EQ(format_text("{3}", {"a"}), "");
    EXPECT_EQ(format_text("{x} {0} {1", {"a"}), "{x} {0} {1");
    EXPECT_EQ(format_text("end {", {}), "end {");
}

TEST(Message, BuiltinFallback)
{
    EXPECT_EQ(builtin_text("err_key_bad_base32"), "The key is not valid Base32.");
    EXPECT_EQ(builtin_text("no_such_message"), "no_such_message");
    EXPECT_EQ(builtin_index("err_ini_bad_section"), std::optional<std::size_t>(0));
    EXPECT_FALSE(builtin_index("no_such_message"));
}

TEST(Message, Render)
{
    const GermanOnlyOne de;
    EXPECT_EQ(render(&de, make_error("err_key_bad_base32", {"x"})), "Kein Base32 (x)");
    EXPECT_EQ(render(&de, "err_key_bad_length", {"10", "64"}), "The key must have 10 to 64 bytes.");
    EXPECT_EQ(render(nullptr, "err_ini_bad_line", {"f:1"}), "f:1: expected \"key = value\"");
}

TEST(Message, ExpectedAndError)
{
    Expected<int> good = 5;
    EXPECT_TRUE(good.ok());
    EXPECT_TRUE(static_cast<bool>(good));
    EXPECT_EQ(*good, 5);
    *good = 6;
    EXPECT_EQ(good.value(), 6);

    const Expected<std::string> cs = std::string("abc");
    EXPECT_EQ(cs->size(), 3U);
    EXPECT_EQ(*cs, "abc");
    Expected<std::string> s = std::string("xy");
    EXPECT_EQ(s->size(), 2U);

    const Expected<int> bad = make_error("id", {"a"});
    EXPECT_FALSE(bad.ok());
    EXPECT_EQ(bad.error(), (Error{"id", {"a"}}));
    EXPECT_TRUE(ok_status().ok());
    EXPECT_EQ(ok_status().value(), Unit{});
}
