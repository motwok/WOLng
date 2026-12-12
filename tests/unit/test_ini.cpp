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

#include "core/ini.hpp"
#include "core/text.hpp"

#include <gtest/gtest.h>

using namespace wolng;

namespace {

bool exact(std::string_view a, std::string_view b)
{
    return a == b;
}

} // namespace

TEST(Ini, Parses)
{
    const auto r = parse_ini("\xEF\xBB\xBF# comment\n; other\n\n[general]\nlisten = 9\r\nlisten=10 @ eth0\n"
                             "  [mac  aa:bb:cc:dd:ee:ff ]  \nshutdown_delay =  5 \nempty =\n",
                             "f.conf");
    ASSERT_TRUE(r.errors.empty());
    ASSERT_EQ(r.document.sections.size(), 2U);
    const auto& g = r.document.sections[0];
    EXPECT_EQ(g.name, "general");
    EXPECT_EQ(g.arg, "");
    EXPECT_EQ(g.location, "f.conf:4");
    ASSERT_EQ(g.entries.size(), 2U);
    EXPECT_EQ(g.entries[1].value, "10 @ eth0");
    EXPECT_EQ(g.entries[1].location, "f.conf:6");
    const auto& m = r.document.sections[1];
    EXPECT_EQ(m.name, "mac");
    EXPECT_EQ(m.arg, "aa:bb:cc:dd:ee:ff");
    EXPECT_EQ(m.entries[0].value, "5");
    EXPECT_EQ(m.entries[1].value, "");
}

TEST(Ini, Errors)
{
    const auto r = parse_ini("x = 1\n[]\n[ ]\n[general\n[general]\nnoequals\n = 3\nok = 1", "f");
    ASSERT_EQ(r.errors.size(), 6U);
    EXPECT_EQ(r.errors[0], make_error("err_ini_outside_section", {"f:1"}));
    EXPECT_EQ(r.errors[1].id, "err_ini_bad_section");
    EXPECT_EQ(r.errors[2].id, "err_ini_bad_section");
    EXPECT_EQ(r.errors[3].id, "err_ini_bad_section");
    EXPECT_EQ(r.errors[4], make_error("err_ini_bad_line", {"f:6"}));
    EXPECT_EQ(r.errors[5].id, "err_ini_bad_line");
    EXPECT_EQ(r.document.sections.back().entries.size(), 1U);
}

TEST(Ini, Write)
{
    IniDocument doc;
    auto& a = doc.add_section("key", "1");
    a.entries.push_back({"secret", "ABC", {}});
    doc.add_section("general");
    EXPECT_EQ(write_ini(doc), "[key 1]\nsecret = ABC\n\n[general]\n");
    EXPECT_EQ(write_ini(IniDocument{}), "");
}

TEST(Ini, SetReplacesInPlace)
{
    const std::string text = "# head\n[general]\nlisten = 9 # x\nrebind = no\nlisten = 10\n\n[host]\nmac = 1\n";
    EXPECT_EQ(ini_set(text, "general", "", "listen", {"7", "8"}, exact),
              "# head\n[general]\nlisten = 7\nlisten = 8\nrebind = no\n\n[host]\nmac = 1\n");
    EXPECT_EQ(ini_set(text, "general", "", "listen", {}, exact), "# head\n[general]\nrebind = no\n\n[host]\nmac = 1\n");
}

TEST(Ini, SetAppendsToSection)
{
    const std::string text = "[general]\nlisten = 9\n; c\n\n\n[host]\n";
    EXPECT_EQ(ini_set(text, "general", "", "rebind", {"no"}, exact),
              "[general]\nlisten = 9\n; c\nrebind = no\n\n\n[host]\n");
    EXPECT_EQ(ini_set("[host]", "host", "", "mac", {"1"}, exact), "[host]\nmac = 1\n");
}

TEST(Ini, SetAddsSection)
{
    EXPECT_EQ(ini_set("", "general", "", "listen", {"9"}, exact), "[general]\nlisten = 9\n");
    EXPECT_EQ(ini_set("[general]\nlisten = 9", "mac", "AA:BB:CC:DD:EE:FF", "shutdown_delay", {"5"}, exact),
              "[general]\nlisten = 9\n\n[mac AA:BB:CC:DD:EE:FF]\nshutdown_delay = 5\n");
    EXPECT_EQ(ini_set("# only\n\n", "host", "", "mac", {"1"}, exact), "# only\n\n[host]\nmac = 1\n");
    EXPECT_EQ(ini_set("[general]\n", "host", "", "mac", {}, exact), "[general]\n");
}

TEST(Ini, SetMatchesArgumentAndKeepsCrlf)
{
    const std::string text = "[mac aa-bb-cc-dd-ee-ff]\r\nshutdown_delay = 1\r\n[mac 11-22-33-44-55-66]\r\n";
    const auto eq = [](std::string_view a, std::string_view b) { return iequals(a, b); };
    EXPECT_EQ(ini_set(text, "mac", "AA-BB-CC-DD-EE-FF", "shutdown_delay", {"2"}, eq),
              "[mac aa-bb-cc-dd-ee-ff]\r\nshutdown_delay = 2\r\n[mac 11-22-33-44-55-66]\r\n");
}
