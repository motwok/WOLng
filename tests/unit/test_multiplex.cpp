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

#include "modules/multiplex/multiplex.hpp"
#include "unit/fakes.hpp"

#include <gtest/gtest.h>

using namespace wolng;
using namespace wolng::test;

namespace {

const Mac web_mac{0x02, 0, 0, 0, 0x20, 0x01};
const Mac all_mac{0x02, 0, 0, 0, 0x20, 0x02};
const Mac db_mac{0x02, 0, 0, 0, 0x20, 0x03};
const Mac other{0x02, 0, 0, 0, 0x20, 0x09};

MultiplexGroup group(std::string name, const Mac& mac, std::vector<std::string> targets)
{
    return MultiplexGroup{std::move(name), mac, std::move(targets)};
}

struct MultiplexTest : ::testing::Test {
    FakeModuleHost host;
    std::unique_ptr<Module> module = make_multiplex_module(host);

    void configure(std::vector<MultiplexGroup> groups)
    {
        ServiceConfig c = default_config();
        c.multiplex = std::move(groups);
        module->configure(c);
    }

    void send(const Mac& mac, std::string_view reason = {})
    {
        Datagram d;
        d.source = ipv4(10, 0, 0, 1);
        d.source_port = 4000;
        PacketParse parse;
        parse.packet = Packet{mac, Password{7, 123456}};
        parse.reason = reason;
        Event e{"discarded", Level::info, {}};
        e.add("src", "10.0.0.1:4000").add("mac", format_mac(mac));
        module->handle(d, parse, e);
    }
};

} // namespace

TEST_F(MultiplexTest, Targets)
{
    EXPECT_EQ(module->name(), "multiplex");
    configure({group("web", web_mac, {"a"})});
    const auto claim = module->claims(web_mac);
    ASSERT_TRUE(claim);
    EXPECT_TRUE(claim->raw);
    EXPECT_EQ(claim->target, (Target{"multiplex:web", "web", {web_mac}}));
    EXPECT_FALSE(module->claims(other));
    std::optional<Claim> asked;
    module->ask(web_mac, [&](std::optional<Claim> c) { asked = std::move(c); });
    EXPECT_TRUE(asked);
    EXPECT_TRUE(module->supports(claim->target, Action::update, false));

    std::vector<Target> listed;
    module->list([&](Expected<std::vector<Target>> r) { listed = *r; });
    EXPECT_EQ(listed, (std::vector<Target>{claim->target}));
    std::string state;
    module->state(claim->target, [&](Expected<std::string> r) { state = *r; });
    EXPECT_EQ(state, "-");
    Outcome outcome;
    module->perform(claim->target, web_mac, Request{}, [&](Outcome o) { outcome = std::move(o); });
    EXPECT_EQ(outcome.kind, Outcome::Kind::failed);
}

TEST_F(MultiplexTest, ChecksTheGroupAndInjects)
{
    configure({group("web", web_mac, {"libvirt:db01", "02:00:00:00:00:44"})});
    host.action = Action::shutdown;
    send(web_mac);
    EXPECT_EQ(host.checked, (std::vector<std::string>{"multiplex:web"}));
    EXPECT_EQ(host.sink.field("executed", "target"), "multiplex:web");
    EXPECT_EQ(host.sink.field("executed", "members"), "2");
    ASSERT_EQ(host.injected.size(), 1U);
    const auto& [targets, in] = host.injected[0];
    EXPECT_EQ(targets, (std::vector<std::string>{"libvirt:db01", "02:00:00:00:00:44"}));
    EXPECT_EQ(in.via, "multiplex:web");
    EXPECT_EQ(in.packet.mac, web_mac);
    EXPECT_EQ(in.result.action, Action::shutdown);
    EXPECT_EQ(in.datagram.source_port, 4000);

    host.reject = true;
    send(web_mac);
    EXPECT_EQ(host.injected.size(), 1U);
}

TEST_F(MultiplexTest, NestedGroupsOncePerPacket)
{
    configure({group("all", all_mac, {"web", "multiplex:db", "x"}), group("web", web_mac, {"db", "y"}),
               group("db", db_mac, {"z"})});
    send(all_mac);
    EXPECT_EQ(host.checked, (std::vector<std::string>{"multiplex:all", "multiplex:web", "multiplex:db"}));
    ASSERT_EQ(host.injected.size(), 3U);
    EXPECT_EQ(host.injected[0].first, (std::vector<std::string>{"z"}));
    EXPECT_EQ(host.injected[0].second.packet.mac, db_mac);
    EXPECT_EQ(host.injected[0].second.via, "multiplex:db");
    EXPECT_EQ(host.injected[1].first, (std::vector<std::string>{"y"}));
    EXPECT_EQ(host.injected[2].first, (std::vector<std::string>{"x"}));
    EXPECT_EQ(host.sink.count("executed"), 3U);
    EXPECT_EQ(host.sink.field("executed", "via"), "multiplex:web");
    EXPECT_EQ(host.sink.field("executed", "src"), "10.0.0.1:4000");
}

TEST_F(MultiplexTest, Discards)
{
    configure({group("web", web_mac, {"a"})});
    send(web_mac, "bad_keyid");
    EXPECT_EQ(host.sink.field("discarded", "reason"), "bad_keyid");
    EXPECT_EQ(host.sink.field("discarded", "target"), "multiplex:web");
    send(other);
    EXPECT_EQ(host.sink.field("discarded", "reason"), "unknown_target");
    EXPECT_TRUE(host.checked.empty());
    EXPECT_TRUE(host.injected.empty());
}
