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

#include "core/profile.hpp"

#include <gtest/gtest.h>

using namespace wolng;

TEST(Profile, Names)
{
    EXPECT_TRUE(valid_profile_name("vbox-1_a.b"));
    for (const auto* bad : {"", "hyperv", "LibVirt", "docker", "Compose", "multiplex", "a b", "a/b", "\xC3\xA4"}) {
        EXPECT_FALSE(valid_profile_name(bad)) << bad;
    }
}

TEST(Profile, CommandSyntax)
{
    EXPECT_EQ(*parse_command(R"(  prog a  "b c" "x\"y\\z\n" {id})"
                             "\t{{x}}"),
              (std::vector<std::string>{"prog", "a", "b c", R"(x"y\z\n)", "{id}", "{{x}}"}));
    EXPECT_EQ(*parse_command("a\"\"b"), (std::vector<std::string>{"ab"}));
    EXPECT_EQ(*parse_command("\"\""), (std::vector<std::string>{""}));
    EXPECT_FALSE(parse_command("").ok());
    EXPECT_FALSE(parse_command("   ").ok());
    EXPECT_EQ(parse_command("a \"open").error().id, "err_cmd_syntax");

    const std::vector<std::string> args{"p", "{mac}", "{id}", "{name}", "x{id}", "{prog}/x"};
    EXPECT_EQ(expand_command(args, {"AA", "7", "vm one"}),
              (std::vector<std::string>{"p", "AA", "7", "vm one", "x{id}", "{prog}/x"}));
}

TEST(Profile, MachineList)
{
    const auto list = parse_machine_list("02:00:00:00:00:01\tid1\tOne \r\n"
                                         "\n"
                                         "02-00-00-00-00-02\tid1\t\n"
                                         "02:00:00:00:00:01\tid1\tOne\n"
                                         "02:00:00:00:00:03\tid2\t\r\n"
                                         "bad line\n"
                                         "00:00:00:00:00:00\tid3\tx\n"
                                         "02:00:00:00:00:04\t \tx\n"
                                         "zz\tid4\tx");
    ASSERT_EQ(list.machines.size(), 2U);
    EXPECT_EQ(list.machines[0].id, "id1");
    EXPECT_EQ(list.machines[0].name, "One");
    EXPECT_EQ(list.machines[0].macs.size(), 2U);
    EXPECT_EQ(list.machines[1].name, "id2");
    EXPECT_EQ(list.bad_lines, (std::vector<std::string>{"bad line", "00:00:00:00:00:00\tid3\tx",
                                                        "02:00:00:00:00:04\t \tx", "zz\tid4\tx"}));
    EXPECT_EQ(first_line(" running \nx"), "running");
    EXPECT_EQ(first_line(""), "");
}
