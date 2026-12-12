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

#include "core/otp.hpp"
#include "platform/crypto.hpp"

#include <gtest/gtest.h>

#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace wolng;

namespace {

std::vector<std::uint8_t> rfc_key()
{
    const std::string s = "12345678901234567890";
    return {s.begin(), s.end()};
}

std::vector<std::uint8_t> from_hex(const std::string& hex)
{
    std::vector<std::uint8_t> out;
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        out.push_back(static_cast<std::uint8_t>(std::stoul(hex.substr(i, 2), nullptr, 16)));
    }
    return out;
}

} // namespace

TEST(Otp, Rfc4226AppendixD)
{
    const std::uint32_t expected[] = {755224, 287082, 359152, 969429, 338314, 254676, 287922, 162583, 399871, 520489};
    const auto key = rfc_key();
    for (std::uint64_t i = 0; i < 10; ++i) {
        EXPECT_EQ(hotp(system_hmac(), key, i), expected[i]);
    }
}

TEST(Otp, Rfc6238AppendixBSha1StartIsTotp)
{
    const std::pair<std::int64_t, std::uint32_t> vectors[] = {
        {59, 287082},       {1111111109, 81804},  {1111111111, 50471},
        {1234567890, 5924}, {2000000000, 279037}, {20000000000, 353130},
    };
    const auto key = rfc_key();
    for (const auto& [t, code] : vectors) {
        EXPECT_EQ(action_code(system_hmac(), key, time_step(t), Action::start), code) << t;
    }
}

TEST(Otp, ActionVectorsFromReference)
{
    std::ifstream in(WOLNG_TEST_DATA_DIR "/action_codes.csv");
    ASSERT_TRUE(in);
    std::string line;
    int count = 0;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        std::stringstream ss(line);
        std::string key, step, action, code;
        std::getline(ss, key, ',');
        std::getline(ss, step, ',');
        std::getline(ss, action, ',');
        std::getline(ss, code, ',');
        EXPECT_EQ(action_code(system_hmac(), from_hex(key), std::stoull(step), static_cast<Action>(std::stoi(action))),
                  std::stoul(code))
            << line;
        ++count;
    }
    EXPECT_EQ(count, 168);
}

TEST(Otp, TimeStep)
{
    EXPECT_EQ(time_step(0), 0U);
    EXPECT_EQ(time_step(29), 0U);
    EXPECT_EQ(time_step(30), 1U);
    EXPECT_EQ(time_step(-1), static_cast<std::uint64_t>(-1));
    EXPECT_EQ(time_step(-30), static_cast<std::uint64_t>(-1));
}

TEST(Otp, ActionNames)
{
    for (int a = 0; a < action_count; ++a) {
        const auto action = static_cast<Action>(a);
        EXPECT_EQ(parse_action(action_name(action)), action);
    }
    EXPECT_EQ(action_name(Action::shutdown_now), "shutdown-now");
    EXPECT_FALSE(parse_action("halt"));
}

TEST(Otp, ConstantTimeEqual)
{
    EXPECT_EQ(constant_time_equal(5, 5), 1U);
    EXPECT_EQ(constant_time_equal(5, 4), 0U);
    EXPECT_EQ(constant_time_equal(0, 0x80000000U), 0U);
}
