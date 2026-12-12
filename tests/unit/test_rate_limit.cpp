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

#include "core/rate_limit.hpp"

#include <gtest/gtest.h>

using namespace wolng;
using namespace std::chrono_literals;

TEST(RateLimit, BucketRefillsFromElapsedTime)
{
    const SteadyTime t0{};
    TokenBucket b(10.0 / 60.0, 10, t0);
    for (int i = 0; i < 10; ++i) {
        EXPECT_TRUE(b.has_token(t0));
        b.consume(t0);
    }
    EXPECT_FALSE(b.has_token(t0));
    b.consume(t0);
    EXPECT_FALSE(b.has_token(t0 + 5s));
    EXPECT_TRUE(b.has_token(t0 + 7s));
    EXPECT_TRUE(b.has_token(t0 + 1h));
    b.consume(t0); // time going backwards does not refill
    EXPECT_TRUE(b.has_token(t0 + 1h));
}

TEST(RateLimit, Take)
{
    const SteadyTime t0{};
    TokenBucket b(1, 2, t0);
    EXPECT_TRUE(b.take(t0));
    EXPECT_TRUE(b.take(t0));
    EXPECT_FALSE(b.take(t0));
    EXPECT_TRUE(b.take(t0 + 1s));
    b.configure(1, 0.5);
    EXPECT_FALSE(b.take(t0 + 10s));
}

TEST(RateLimit, DropReportOncePerMinute)
{
    const SteadyTime t0{};
    TokenBucket b(1, 1, t0);
    EXPECT_EQ(b.note_drop(t0), 1U);
    EXPECT_FALSE(b.note_drop(t0 + 1s));
    EXPECT_FALSE(b.note_drop(t0 + 59s));
    EXPECT_EQ(b.note_drop(t0 + 60s), 3U);
}

TEST(RateLimit, KeyedPerIpAndIpv6Prefix)
{
    const SteadyTime t0{};
    KeyedBuckets k(0, 1, 2);
    EXPECT_TRUE(k.bucket(ipv4(10, 0, 0, 1), t0).take(t0));
    EXPECT_FALSE(k.bucket(ipv4(10, 0, 0, 1), t0).take(t0));
    EXPECT_TRUE(k.bucket(ipv4(10, 0, 0, 2), t0).take(t0));
    EXPECT_EQ(k.size(), 2U);

    // Same /64 shares one bucket; a third key replaces the least recently used (10.0.0.1).
    k.bucket(ipv4(10, 0, 0, 2), t0);
    EXPECT_TRUE(k.bucket(*parse_ip("2001:db8::1"), t0).take(t0));
    EXPECT_FALSE(k.bucket(*parse_ip("2001:db8::ffff"), t0).take(t0));
    EXPECT_EQ(k.size(), 2U);
    EXPECT_FALSE(k.bucket(ipv4(10, 0, 0, 2), t0).take(t0));
    EXPECT_TRUE(k.bucket(ipv4(10, 0, 0, 1), t0).take(t0));

    k.configure(1, 5);
    EXPECT_TRUE(k.bucket(ipv4(10, 0, 0, 1), t0).take(t0 + 1s));
}
