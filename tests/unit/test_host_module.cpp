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

#include "modules/host/host_module.hpp"
#include "unit/fakes.hpp"

#include <gtest/gtest.h>

using namespace wolng;
using namespace wolng::test;

namespace {

const Mac own{0x02, 0, 0, 0, 0, 0x31};
const Mac nic{0x02, 0, 0, 0, 0, 0x99};

struct HostModuleTest : ::testing::Test {
    FakeModuleHost host;
    FakeHost control;
    HostModule module{host, control, [] { return std::string("pc"); }};
    ServiceConfig config = default_config();

    void SetUp() override
    {
        NetInterface eth;
        eth.mac = nic;
        NetInterface lo;
        lo.loopback = true;
        lo.mac = Mac{};
        NetInterface none;
        host.nics = {eth, lo, none};
    }
};

} // namespace

TEST_F(HostModuleTest, MacsAndClaims)
{
    module.configure(config);
    EXPECT_EQ(module.name(), "host");
    EXPECT_TRUE(module.own_delay());
    EXPECT_EQ(module.macs(), std::set<Mac>{nic});
    const auto c = module.claims(nic);
    ASSERT_TRUE(c);
    EXPECT_EQ(c->target, (Target{"host", "pc", {nic}}));
    EXPECT_FALSE(c->raw);
    EXPECT_FALSE(module.claims(own));
    std::optional<Claim> asked;
    module.ask(nic, [&](std::optional<Claim> a) { asked = a; });
    EXPECT_TRUE(asked);

    config.host_macs = {own};
    module.configure(config);
    EXPECT_EQ(module.macs(), std::set<Mac>{own});
    config.host_enabled = false;
    module.configure(config);
    EXPECT_FALSE(module.claims(own));

    std::vector<Target> list;
    module.list([&](Expected<std::vector<Target>> l) { list = *l; });
    EXPECT_EQ(list, (std::vector<Target>{{"host", "pc", {own}}}));
    std::string state;
    module.state(list[0], [&](Expected<std::string> s) { state = *s; });
    EXPECT_EQ(state, "-");
}

TEST_F(HostModuleTest, Actions)
{
    module.configure(config);
    const Target t{"host", "pc", {nic}};
    EXPECT_TRUE(module.supports(t, Action::shutdown, false));
    EXPECT_TRUE(module.supports(t, Action::restart, false));
    EXPECT_TRUE(module.supports(t, Action::shutdown_now, false));
    EXPECT_TRUE(module.supports(t, Action::start, true));
    EXPECT_FALSE(module.supports(t, Action::start, false));
    EXPECT_FALSE(module.supports(t, Action::stop, true));

    std::vector<Outcome> outcomes;
    const auto collect = [&](Outcome o) { outcomes.push_back(o); };
    Request r;
    r.action = Action::shutdown_now;
    r.source = ipv4(10, 0, 0, 1);
    module.perform(t, nic, r, collect);
    ASSERT_EQ(control.scheduled.size(), 1U);
    EXPECT_EQ(control.scheduled[0].action, Action::shutdown);
    EXPECT_EQ(control.scheduled[0].message, "WOLng: shutdown requested by 10.0.0.1");
    r.action = Action::restart;
    r.delay = std::chrono::seconds(9);
    control.schedule_result = make_error("err_x");
    module.perform(t, nic, r, collect);
    EXPECT_EQ(control.scheduled[1].delay, 9U);
    EXPECT_EQ(control.scheduled[1].message, "WOLng: restart requested by 10.0.0.1");
    EXPECT_EQ(outcomes[0].kind, Outcome::Kind::executed);
    EXPECT_EQ(outcomes[1].kind, Outcome::Kind::failed);

    r.action = Action::start;
    module.perform(t, nic, r, collect);
    EXPECT_EQ(outcomes[2].kind, Outcome::Kind::canceled);
    control.cancel_result = false;
    module.perform(t, nic, r, collect);
    EXPECT_EQ(outcomes[3].kind, Outcome::Kind::unchanged);
    control.cancel_result = make_error("err_x");
    module.perform(t, nic, r, collect);
    EXPECT_EQ(outcomes[4].kind, Outcome::Kind::failed);
}

TEST(HostModuleFactory, Builds)
{
    FakeModuleHost host;
    auto module = make_host_module(host);
    EXPECT_EQ(module->name(), "host");
    // The default handle() of a module ignores raw packets.
    module->handle(Datagram{}, PacketParse{}, Event{"x", Level::info, {}});
    EXPECT_TRUE(host.sink.events.empty());
}
