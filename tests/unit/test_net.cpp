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

#include "core/net.hpp"

#include <gtest/gtest.h>

using namespace wolng;

TEST(Net, ParseIpv4)
{
    const auto ip = parse_ip("192.168.0.255");
    ASSERT_TRUE(ip);
    EXPECT_EQ(ip->family, Family::v4);
    EXPECT_EQ(*ip, ipv4(192, 168, 0, 255));
    EXPECT_EQ(format_ip(*ip), "192.168.0.255");
    for (const char* bad : {"1.2.3", "1.2.3.4.5", "1.2.3.256", "01.2.3.4", "1.2..4", "a.b.c.d", ""}) {
        EXPECT_FALSE(parse_ip(bad)) << bad;
    }
}

TEST(Net, ParseIpv6)
{
    const std::pair<const char*, const char*> cases[] = {
        {"::1", "::1"},
        {"::", "::"},
        {"fe80::1:2", "fe80::1:2"},
        {"2001:DB8:0:0:1:0:0:1", "2001:db8::1:0:0:1"},
        {"2001:db8:0:0:0:0:2:1", "2001:db8::2:1"},
        {"1:0:0:2:0:0:0:3", "1:0:0:2::3"},
        {"1:2:3:4:5:6:7:8", "1:2:3:4:5:6:7:8"},
        {"1:0:2:3:4:5:6:7", "1:0:2:3:4:5:6:7"},
        {"::ffff:10.0.0.1", "::ffff:10.0.0.1"},
        {"64:ff9b::192.0.2.33", "64:ff9b::c000:221"},
        {"1::", "1::"},
        {"0:0:0:0:0:0:0:1", "::1"},
        {"0abc:0:0:0:0:0:0:0", "abc::"},
    };
    for (const auto& [in, out] : cases) {
        const auto ip = parse_ip(in);
        ASSERT_TRUE(ip) << in;
        EXPECT_EQ(ip->family, Family::v6);
        EXPECT_EQ(format_ip(*ip), out);
    }
    for (const char* bad : {":::", "1::2::3", "1:2:3:4:5:6:7", "1:2:3:4:5:6:7:8:9", "12345::", "g::", "::1.2.3",
                            "1:2:3:4:5:6:7::8", "1:2:3:4:5:6:7:8::", ":1:2:3:4:5:6:7:8", "1.2.3.4::"}) {
        EXPECT_FALSE(parse_ip(bad)) << bad;
    }
}

TEST(Net, Broadcast)
{
    EXPECT_TRUE(is_limited_broadcast(ipv4(255, 255, 255, 255)));
    EXPECT_FALSE(is_limited_broadcast(ipv4(255, 255, 255, 0)));
    EXPECT_EQ(directed_broadcast(ipv4(192, 168, 10, 7), 24), ipv4(192, 168, 10, 255));
    EXPECT_EQ(directed_broadcast(ipv4(10, 1, 2, 3), 13), ipv4(10, 7, 255, 255));
    EXPECT_EQ(directed_broadcast(ipv4(10, 1, 2, 3), 32), ipv4(10, 1, 2, 3));
}

TEST(Net, Cidr)
{
    const auto net = parse_cidr("192.168.10.0/23");
    ASSERT_TRUE(net);
    EXPECT_TRUE(net->contains(ipv4(192, 168, 11, 9)));
    EXPECT_FALSE(net->contains(ipv4(192, 168, 12, 0)));
    EXPECT_FALSE(net->contains(*parse_ip("::1")));
    EXPECT_TRUE(parse_cidr("0.0.0.0/0")->contains(ipv4(1, 2, 3, 4)));
    const auto v6 = parse_cidr("2001:db8::/32");
    ASSERT_TRUE(v6);
    EXPECT_TRUE(v6->contains(*parse_ip("2001:db8:1::5")));
    EXPECT_FALSE(v6->contains(*parse_ip("2001:db9::")));
    for (const char* bad : {"192.168.0.0", "192.168.0.0/33", "x/24", "::/129", "1.2.3.4/"}) {
        EXPECT_FALSE(parse_cidr(bad)) << bad;
    }
}

TEST(Net, Port)
{
    EXPECT_EQ(parse_port("9"), 9);
    EXPECT_EQ(parse_port("65535"), 65535);
    EXPECT_FALSE(parse_port("0"));
    EXPECT_FALSE(parse_port("65536"));
    EXPECT_FALSE(parse_port("x"));
}

TEST(Net, Listen)
{
    auto e = parse_listen("9");
    ASSERT_TRUE(e);
    EXPECT_EQ(e->port, 9);
    EXPECT_EQ(e->binding.kind, Binding::Kind::none);
    EXPECT_EQ(e->text, "9");

    e = parse_listen(" 40000 @ 192.168.1.2 ");
    ASSERT_TRUE(e);
    EXPECT_EQ(e->port, 40000);
    EXPECT_EQ(e->binding.kind, Binding::Kind::address);
    EXPECT_EQ(e->binding.address, ipv4(192, 168, 1, 2));
    EXPECT_EQ(e->text, "40000 @ 192.168.1.2");

    e = parse_listen("9@fe80::1");
    ASSERT_TRUE(e);
    EXPECT_EQ(e->binding.kind, Binding::Kind::address);

    e = parse_listen("9 @ 10.0.0.0/8");
    ASSERT_TRUE(e);
    EXPECT_EQ(e->binding.kind, Binding::Kind::network);
    EXPECT_EQ(e->binding.network.prefix, 8);

    e = parse_listen("9 @ 12");
    ASSERT_TRUE(e);
    EXPECT_EQ(e->binding.kind, Binding::Kind::interface_index);
    EXPECT_EQ(e->binding.index, 12U);

    e = parse_listen("9 @ Ethernet 2");
    ASSERT_TRUE(e);
    EXPECT_EQ(e->binding.kind, Binding::Kind::interface_name);
    EXPECT_EQ(e->binding.name, "Ethernet 2");

    for (const char* bad : {"", "0", "x", "9 @", "9 @ 10.0.0.0/40", "@ eth0"}) {
        EXPECT_FALSE(parse_listen(bad)) << bad;
    }
}

TEST(Net, Address)
{
    auto a = parse_address("192.168.1.255");
    ASSERT_TRUE(a);
    EXPECT_TRUE(a->ip);
    EXPECT_FALSE(a->port);

    a = parse_address("192.168.1.255:7");
    ASSERT_TRUE(a);
    EXPECT_EQ(a->host, "192.168.1.255");
    EXPECT_EQ(a->port, 7);

    a = parse_address("fe80::1");
    ASSERT_TRUE(a);
    EXPECT_EQ(a->ip->family, Family::v6);
    EXPECT_FALSE(a->port);

    a = parse_address("[2001:db8::1]:4000");
    ASSERT_TRUE(a);
    EXPECT_EQ(a->host, "2001:db8::1");
    EXPECT_EQ(a->port, 4000);

    a = parse_address("[::1]");
    ASSERT_TRUE(a);
    EXPECT_FALSE(a->port);

    a = parse_address("nas.example:9");
    ASSERT_TRUE(a);
    EXPECT_EQ(a->host, "nas.example");
    EXPECT_FALSE(a->ip);
    EXPECT_EQ(a->port, 9);

    a = parse_address("my_host");
    ASSERT_TRUE(a);
    EXPECT_FALSE(a->port);

    for (const char* bad : {"[::1", "[1.2.3.4]", "[::1]x", "[::1]:0", "host:0", "a:b:c", "bad host", "", "[zz]"}) {
        EXPECT_FALSE(parse_address(bad)) << bad;
    }
}

TEST(Net, Hostname)
{
    EXPECT_TRUE(is_valid_hostname("a-b.c_d"));
    EXPECT_FALSE(is_valid_hostname(""));
    EXPECT_FALSE(is_valid_hostname(std::string(254, 'a')));
    EXPECT_FALSE(is_valid_hostname("a/b"));
}

TEST(Net, Forward)
{
    auto f = parse_forward("192.168.20.255:9");
    ASSERT_TRUE(f);
    EXPECT_EQ(f->destination.port, 9);
    EXPECT_TRUE(f->iface.empty());

    f = parse_forward("[2001:db8::5]:9 @ eth1");
    ASSERT_TRUE(f);
    EXPECT_EQ(f->iface, "eth1");
    EXPECT_EQ(f->text, "[2001:db8::5]:9 @ eth1");

    f = parse_forward("relay.example:4009");
    ASSERT_TRUE(f);
    EXPECT_EQ(f->destination.host, "relay.example");

    for (const char* bad : {"192.168.20.255", "::1", "host:9 @", "[::1]"}) {
        EXPECT_FALSE(parse_forward(bad)) << bad;
    }
}
