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

#include "sender/sender.hpp"
#include "unit/fakes.hpp"

#include <gtest/gtest.h>

#include <sstream>

using namespace wolng;
using namespace wolng::test;

namespace {

struct Sent {
    IpAddress ip;
    std::uint16_t port;
    std::vector<std::uint8_t> payload;
};

struct Sender : ::testing::Test {
    FakeClock clock;
    std::map<std::string, std::string> files;
    std::vector<Sent> sent;
    std::vector<std::int64_t> sleeps;
    std::ostringstream out;
    std::ostringstream err;
    std::string stdin_text;
    bool fail_read = false;
    bool fail_write = false;
    bool fail_send = false;
    const HmacSha1* hmac = &system_hmac();
    SenderEnv env;

    void SetUp() override
    {
        env.default_config = "default.conf";
        env.read_file = [this](const std::string& p) -> Expected<std::string> {
            if (fail_read) {
                return make_error("err_insecure_file", {p, "chmod"});
            }
            return files.count(p) != 0 ? files[p] : std::string();
        };
        env.write_file = [this](const std::string& p, const std::string& c) -> Status {
            if (fail_write) {
                return make_error("err_file", {"write", p, "x"});
            }
            files[p] = c;
            return ok_status();
        };
        env.clock = &clock;
        env.random = [](std::span<std::uint8_t> b) {
            for (auto& x : b) {
                x = 1;
            }
        };
        env.resolve = [](const std::string& host) -> Expected<IpAddress> {
            if (host == "nas.example") {
                return ipv4(10, 0, 0, 5);
            }
            return make_error("err_resolve", {host, "unknown"});
        };
        env.send = [this](const IpAddress& ip, std::uint16_t port, std::span<const std::uint8_t> p) -> Status {
            if (fail_send) {
                return make_error("err_send", {format_ip(ip), std::to_string(port), "x"});
            }
            sent.push_back({ip, port, {p.begin(), p.end()}});
            return ok_status();
        };
        env.sleep_until = [this](std::int64_t t) {
            sleeps.push_back(t);
            clock.unix = t;
        };
        env.read_stdin = [this] { return stdin_text; };
        env.host_name = [] { return std::string("pc"); };
        env.out = &out;
        env.err = &err;
    }

    int run(std::vector<std::string> args)
    {
        env.hmac = hmac;
        out.str({});
        err.str({});
        return sender_cli(args, env);
    }

    Packet last() const { return *parse_packet(sent.back().payload).packet; }
};

// All codes equal until the sender has waited once.
class ZeroThenRealHmac : public HmacSha1 {
public:
    Sha1Digest compute(std::span<const std::uint8_t> key, std::span<const std::uint8_t> msg) const override
    {
        return zero ? Sha1Digest{} : system_hmac().compute(key, msg);
    }
    bool zero = true;
};

} // namespace

TEST_F(Sender, HelpVersionUsage)
{
    EXPECT_EQ(run({"help"}), 0);
    EXPECT_NE(out.str().find("wolng target add"), std::string::npos);
    EXPECT_EQ(run({"-h"}), 0);
    EXPECT_EQ(run({"--help"}), 0);
    EXPECT_EQ(run({"version"}), 0);
    EXPECT_EQ(out.str().rfind("wolng ", 0), 0U);
    EXPECT_EQ(run({}), 2);
    EXPECT_EQ(run({"version", "x"}), 2);
    EXPECT_EQ(run({"help", "x"}), 2);
    EXPECT_EQ(run({"-config"}), 2);
}

TEST_F(Sender, PlainStartToBroadcast)
{
    EXPECT_EQ(run({"aa:bb:cc:dd:ee:ff"}), 0);
    ASSERT_EQ(sent.size(), 1U);
    EXPECT_EQ(sent[0].ip, ipv4(255, 255, 255, 255));
    EXPECT_EQ(sent[0].port, 9);
    EXPECT_EQ(sent[0].payload.size(), 102U);
}

TEST_F(Sender, KeysAndTargets)
{
    EXPECT_EQ(run({"key", "generate", "3", "-comment", "laptop"}), 0);
    EXPECT_NE(out.str().find("otpauth://totp/WOLng:pc-3?secret="), std::string::npos);
    EXPECT_EQ(run({"key", "generate", "3"}), 1);
    EXPECT_EQ(run({"key", "generate", "3", "-force"}), 0);
    EXPECT_EQ(run({"key", "list"}), 0);
    EXPECT_EQ(out.str(), "3\tlaptop\n");
    EXPECT_EQ(run({"key", "set", "4", test_key_b32}), 0);
    stdin_text = test_key_b32;
    EXPECT_EQ(run({"key", "set", "4", "-", "-comment", "x"}), 0);
    EXPECT_EQ(run({"key", "set", "4", "!!"}), 1);
    EXPECT_EQ(run({"key", "show", "4"}), 0);
    EXPECT_EQ(out.str(), std::string(test_key_b32) + "\n");
    EXPECT_EQ(run({"key", "show", "9"}), 1);
    EXPECT_EQ(run({"key", "frob", "4"}), 2);
    EXPECT_EQ(run({"key", "show", "x"}), 2);
    EXPECT_EQ(run({"key", "show"}), 2);
    EXPECT_EQ(run({"key"}), 2);
    EXPECT_EQ(run({"key", "delete", "3"}), 0);

    EXPECT_EQ(run({"target", "add", "nas", "02:00:00:00:00:10", "nas.example:7", "-keyid", "4"}), 0);
    EXPECT_EQ(run({"target", "add", "v6", "02:00:00:00:00:11", "[fe80::1]"}), 0);
    EXPECT_EQ(run({"target", "add", "pc", "02:00:00:00:00:12"}), 0);
    EXPECT_EQ(run({"target", "list"}), 0);
    EXPECT_EQ(out.str(), "nas\t02:00:00:00:00:10\tnas.example\t7\t4\n"
                         "pc\t02:00:00:00:00:12\t-\t-\t-\n"
                         "v6\t02:00:00:00:00:11\tfe80::1\t-\t-\n");
    for (std::vector<std::string> bad :
         std::vector<std::vector<std::string>>{{"target", "add", "key", "02:00:00:00:00:10"},
                                               {"target", "add", "02:00:00:00:00:13", "02:00:00:00:00:10"},
                                               {"target", "add", "x", "zz"},
                                               {"target", "add", "x", "00:00:00:00:00:00"},
                                               {"target", "add", "x", "02:00:00:00:00:10", "bad host"},
                                               {"target", "add", "x"},
                                               {"target", "add", "x", "02:00:00:00:00:10", "-keyid", "0"},
                                               {"target", "frob"},
                                               {"target"}}) {
        EXPECT_EQ(run(bad), 2) << bad[2];
    }
    EXPECT_EQ(run({"target", "remove", "pc"}), 0);
    EXPECT_EQ(run({"target", "remove", "pc"}), 1);

    const auto text = files["default.conf"];
    EXPECT_NE(text.find("[target nas]\nmac = 02:00:00:00:00:10\naddress = nas.example\nport = 7\nkeyid = 4\n"),
              std::string::npos);

    EXPECT_EQ(run({"nas", "-action", "shutdown"}), 0);
    EXPECT_EQ(sent.back().ip, ipv4(10, 0, 0, 5));
    EXPECT_EQ(sent.back().port, 7);
    const auto p = last();
    ASSERT_TRUE(p.password);
    EXPECT_EQ(p.password->keyid, 4U);
    EXPECT_EQ(p.password->code, action_code(system_hmac(), test_key(), time_step(clock.unix), Action::shutdown));

    EXPECT_EQ(run({"nas", "192.168.1.255", "-port", "9"}), 0);
    EXPECT_EQ(sent.back().ip, ipv4(192, 168, 1, 255));
    EXPECT_EQ(sent.back().port, 9);
    EXPECT_EQ(run({"v6", "-keyid", "4"}), 0);
    EXPECT_EQ(sent.back().ip, *parse_ip("fe80::1"));
    EXPECT_EQ(run({"unknown"}), 1);
    EXPECT_EQ(run({"nas", "other.example"}), 1);

    fail_write = true;
    EXPECT_EQ(run({"target", "remove", "nas"}), 1);
    fail_write = false;
    fail_read = true;
    EXPECT_EQ(run({"target", "list"}), 1);
    EXPECT_EQ(run({"key", "list"}), 1);
    EXPECT_EQ(run({"nas"}), 1);
}

TEST_F(Sender, KeySelection)
{
    files["default.conf"] = "[general]\nkeyid = 5\n[key 5]\nsecret = " + std::string(test_key_b32) + "\n";
    EXPECT_EQ(run({"02:00:00:00:00:01", "127.0.0.1:4000"}), 0);
    EXPECT_EQ(last().password->keyid, 5U);
    EXPECT_EQ(sent.back().port, 4000);

    // -key overrides the file; with a value it warns.
    EXPECT_EQ(run({"02:00:00:00:00:01", "-keyid", "8", "-key", "MFRGGZDFMZTWQ2LK"}), 0);
    EXPECT_NE(err.str().find("Warning"), std::string::npos);
    EXPECT_EQ(last().password->keyid, 8U);
    stdin_text = "MFRGGZDFMZTWQ2LK";
    EXPECT_EQ(run({"02:00:00:00:00:01", "-keyid", "8", "-key", "-"}), 0);
    EXPECT_TRUE(err.str().empty());
    EXPECT_EQ(run({"02:00:00:00:00:01", "-keyid", "8", "-key", "x!"}), 1);

    EXPECT_EQ(run({"02:00:00:00:00:01", "-keyid", "6"}), 1); // key id without key
    EXPECT_EQ(run({"02:00:00:00:00:01", "-keyid", "6", "-code", "123456"}), 0);
    EXPECT_EQ(last().password->code, 123456U);

    EXPECT_EQ(run({"target", "add", "t", "02:00:00:00:00:01"}), 0);
    EXPECT_NE(files["default.conf"].find("[general]\nkeyid = 5\n"), std::string::npos);

    files["default.conf"] = "";
    EXPECT_EQ(run({"02:00:00:00:00:01", "-key", "MFRGGZDFMZTWQ2LK"}), 2);
    EXPECT_EQ(run({"02:00:00:00:00:01", "-action", "stop"}), 1);
    EXPECT_NE(err.str().find("needs a key"), std::string::npos);
    EXPECT_EQ(run({"02:00:00:00:00:01", "-code", "123456"}), 2);
    EXPECT_EQ(run({"02:00:00:00:00:01", "-keyid", "1", "-code", "123456", "-action", "stop"}), 2);
    EXPECT_EQ(run({"02:00:00:00:00:01", "-keyid", "1", "-code", "123456", "-key", "MFRGGZDFMZTWQ2LK"}), 2);
    for (std::vector<std::string> bad : std::vector<std::vector<std::string>>{{"02:00:00:00:00:01", "-code", "12345"},
                                                                              {"02:00:00:00:00:01", "-code", "1234567"},
                                                                              {"02:00:00:00:00:01", "-action", "halt"},
                                                                              {"02:00:00:00:00:01", "-port", "0"},
                                                                              {"02:00:00:00:00:01", "bad host"},
                                                                              {"02:00:00:00:00:01", "a", "b"},
                                                                              {"02:00:00:00:00:01", "-keyid", "x"},
                                                                              {"02:00:00:00:00:01", "-unknown"},
                                                                              {"02:00:00:00:00:01", "-keyid"}}) {
        EXPECT_EQ(run(bad), 2) << bad[1];
    }
}

TEST_F(Sender, StoreErrors)
{
    files["default.conf"] = "[other]\n[general]\nfoo = 1\nkeyid = 0\n[target t]\naddress = [::1]:9\nport = 0\n"
                            "[target help]\n[key 1]\n";
    EXPECT_EQ(run({"key", "list"}), 1);
    EXPECT_NE(err.str().find("secret is missing"), std::string::npos);
    files["x.conf"] = "";
    EXPECT_EQ(run({"-config", "x.conf", "key", "generate", "1"}), 0);
    EXPECT_FALSE(files["x.conf"].empty());
    fail_write = true;
    EXPECT_EQ(run({"-config", "x.conf", "key", "generate", "2"}), 1);
}

TEST_F(Sender, SendFailures)
{
    fail_send = true;
    EXPECT_EQ(run({"02:00:00:00:00:01", "10.0.0.1"}), 1);
    fail_send = false;
    EXPECT_EQ(run({"02:00:00:00:00:01", "nas.example"}), 0);
    EXPECT_EQ(sent.back().ip, ipv4(10, 0, 0, 5));
    EXPECT_EQ(run({"02:00:00:00:00:01", "[2001:db8::1]:7"}), 0);
    EXPECT_EQ(sent.back().port, 7);
}

TEST_F(Sender, WaitsOnAmbiguousCode)
{
    ZeroThenRealHmac h;
    hmac = &h;
    const auto start = clock.unix;
    env.sleep_until = [&](std::int64_t t) {
        sleeps.push_back(t);
        clock.unix = t;
        h.zero = false;
    };
    files["default.conf"] = "[key 5]\nsecret = " + std::string(test_key_b32) + "\n";
    EXPECT_EQ(run({"02:00:00:00:00:01", "-keyid", "5", "-action", "stop"}), 0);
    ASSERT_EQ(sleeps.size(), 1U);
    EXPECT_EQ(sleeps[0], (start / 30 + 1) * 30);
    EXPECT_NE(err.str().find("waiting"), std::string::npos);
}

TEST(SenderHelpers, CodeCollides)
{
    class Zero : public HmacSha1 {
    public:
        Sha1Digest compute(std::span<const std::uint8_t>, std::span<const std::uint8_t>) const override { return {}; }
    } zero;
    const auto key = test_key();
    EXPECT_TRUE(code_collides(zero, key, 100, Action::start));
    EXPECT_FALSE(code_collides(system_hmac(), key, time_step(1700000000), Action::start));
}
