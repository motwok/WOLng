// SPDX-License-Identifier: AGPL-3.0-or-later
#include "core/replay.hpp"

#include <gtest/gtest.h>

using namespace wolng;
using namespace std::chrono_literals;

namespace {

const SteadyTime t0 = SteadyTime{} + 1000s;

Packet packet(std::uint8_t last, std::uint32_t keyid, std::uint32_t code)
{
    return Packet{Mac{0x02, 0, 0, 0, 0, last}, Password{keyid, code}};
}

} // namespace

TEST(Replay, CodeLifetime)
{
    EXPECT_EQ(code_lifetime(0), 30s);
    EXPECT_EQ(code_lifetime(1), 90s);
    EXPECT_EQ(code_lifetime(10), 630s);
}

TEST(Replay, StartupWindow)
{
    ReplayGuard g;
    EXPECT_FALSE(g.starting(t0));
    g.start(t0, 90s);
    EXPECT_TRUE(g.starting(t0));
    EXPECT_TRUE(g.starting(t0 + 89s));
    EXPECT_FALSE(g.starting(t0 + 90s));
    g.start(t0, 0s);
    EXPECT_FALSE(g.starting(t0));
}

TEST(Replay, RemembersMacKeyAndCode)
{
    ReplayGuard g;
    const auto p = packet(1, 7, 123456);
    EXPECT_FALSE(g.seen(p, t0));
    g.remember(p, t0, 1);
    EXPECT_TRUE(g.seen(p, t0 + 89s));
    EXPECT_FALSE(g.seen(packet(2, 7, 123456), t0));
    EXPECT_FALSE(g.seen(packet(1, 8, 123456), t0));
    EXPECT_FALSE(g.seen(packet(1, 7, 123457), t0));
    g.remember(packet(2, 7, 1), t0 + 60s, 0);
    EXPECT_EQ(g.size(), 2U);
    EXPECT_FALSE(g.seen(p, t0 + 90s));
    EXPECT_EQ(g.size(), 0U);
    g.remember(p, t0, 1);
    g.start(t0, 0s);
    EXPECT_EQ(g.size(), 0U);
}
