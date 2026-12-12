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

#include "modules/relay/relay.hpp"
#include "unit/fakes.hpp"

#include <gtest/gtest.h>

#include <mutex>
#include <thread>

using namespace wolng;
using namespace wolng::test;

namespace {

const Mac mac{0x02, 0, 0, 0, 0, 0x07};

// post() may come from the resolver thread.
class ThreadLoop : public FakeLoop {
public:
    void post(std::function<void()> fn) override
    {
        std::lock_guard lock(mutex);
        posted.push_back(std::move(fn));
    }
    bool wait_posted()
    {
        for (int i = 0; i < 200; ++i) {
            {
                std::lock_guard lock(mutex);
                if (!posted.empty()) {
                    auto list = std::move(posted);
                    posted.clear();
                    for (auto& fn : list) {
                        fn();
                    }
                    return true;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    }
    std::mutex mutex;
};

class FakeSender : public UdpSender {
public:
    Status send(const IpAddress& ip, std::uint16_t port, std::span<const std::uint8_t> payload,
                const std::string& iface) override
    {
        if (fail) {
            return make_error("err_send", {format_ip(ip), std::to_string(port), "x"});
        }
        sent.push_back({ip, port, {payload.begin(), payload.end()}, iface});
        return ok_status();
    }
    bool is_own_port(std::uint16_t port) const override { return port == 5555; }

    struct Item {
        IpAddress ip;
        std::uint16_t port;
        std::vector<std::uint8_t> payload;
        std::string iface;
    };
    std::vector<Item> sent;
    bool fail = false;
};

class RelayHost : public FakeModuleHost {
public:
    EventLoop& loop() override { return thread_loop; }
    std::optional<VerifyResult> check(const Datagram&, const Packet& p, const std::string& id, Event& e) override
    {
        checked.push_back(id);
        e.add("target", id);
        if (!p.password || reject) {
            return std::nullopt;
        }
        VerifyResult r;
        r.kind = VerifyResult::Kind::accepted;
        r.action = action;
        r.with_totp = true;
        return r;
    }
    ThreadLoop thread_loop;
};

struct RelayTest : ::testing::Test {
    RelayHost host;
    CaptureSink& sink = host.sink;
    FakeClock& clock = host.fake_clock;
    ThreadLoop& loop = host.thread_loop;
    RelayHost& context = host;
    FakeSender* sender = nullptr;
    std::unique_ptr<Relay> relay;

    void make(const std::string& text)
    {
        auto s = std::make_unique<FakeSender>();
        sender = s.get();
        relay = std::make_unique<Relay>(host, std::move(s), [](const std::string& name) -> Expected<IpAddress> {
            if (name == "relay.example") {
                return ipv4(10, 9, 9, 9);
            }
            return make_error("err_resolve", {name, "unknown"});
        });
        const auto parsed = parse_ini(text, "c");
        const auto loaded = load_config(parsed.document, all_modules());
        EXPECT_TRUE(loaded.errors.empty());
        relay->configure(loaded.config);
    }

    void handle(std::vector<std::uint8_t> payload, IpAddress src = ipv4(10, 0, 0, 1), std::uint16_t port = 4000)
    {
        Datagram d;
        d.payload = std::move(payload);
        d.source = src;
        d.source_port = port;
        const auto parse = parse_packet(d.payload);
        Event e{"discarded", Level::info, {}};
        relay->handle(d, parse, e);
    }

    static std::vector<std::uint8_t> packet(std::optional<Password> pw, Mac m = mac)
    {
        return build_packet(Packet{m, pw});
    }
};

} // namespace

TEST_F(RelayTest, ForwardsUncheckedUnchanged)
{
    make("[relay]\nforward = 192.168.2.255:9\nforward = [2001:db8::1]:4009 @ eth1\n");
    EXPECT_FALSE(relay->claims(mac));
    auto p = packet(Password{1, 2});
    p[104] = 0; // keyid 0: still forwarded unchecked (RL-6)
    p[103] = 0;
    p[102] = 0;
    handle(p);
    ASSERT_EQ(sender->sent.size(), 2U);
    EXPECT_EQ(sender->sent[0].ip, ipv4(192, 168, 2, 255));
    EXPECT_EQ(sender->sent[0].payload, p);
    EXPECT_EQ(sender->sent[1].port, 4009);
    EXPECT_EQ(sender->sent[1].iface, "eth1");
    EXPECT_EQ(sink.field("forwarded", "verified"), "no");
    EXPECT_EQ(sink.field("forwarded", "size"), "108");
    EXPECT_TRUE(context.checked.empty());
}

TEST_F(RelayTest, TargetsPerMacAndUnknown)
{
    make("[relay]\nforward = 1.1.1.1:9\nforward_unknown = no\n[mac 02:00:00:00:00:07]\nforward = 2.2.2.2:9\n"
         "[mac 02:00:00:00:00:08]\nshutdown_delay = 1\n");
    handle(packet(std::nullopt));
    EXPECT_EQ(sender->sent.back().ip, ipv4(2, 2, 2, 2));
    handle(packet(std::nullopt, Mac{2, 0, 0, 0, 0, 8}));
    EXPECT_EQ(sender->sent.back().ip, ipv4(1, 1, 1, 1));
    handle(packet(std::nullopt, Mac{2, 0, 0, 0, 0, 9}));
    EXPECT_EQ(sink.field("discarded", "reason"), "unknown_target");
    EXPECT_EQ(sender->sent.size(), 2U);

    make("[relay]\nforward_unknown = yes\n");
    handle(packet(std::nullopt, Mac{2, 0, 0, 0, 0, 10}));
    EXPECT_EQ(sink.count("discarded"), 2U);
}

TEST_F(RelayTest, ProtectionAndStripping)
{
    make("[relay]\nforward = 1.1.1.1:9\nprotect_mode = include\nprotect = 02:00:00:00:00:07\n"
         "strip_password = yes\n[mac 02:00:00:00:00:08]\nstrip_password = no\n");
    handle(packet(Password{1, 2}));
    EXPECT_EQ(context.checked.back(), "02:00:00:00:00:07");
    EXPECT_EQ(sender->sent.back().payload.size(), 102U);
    EXPECT_EQ(sink.field("forwarded", "verified"), "yes");

    context.action = Action::stop;
    handle(packet(Password{1, 3}));
    EXPECT_EQ(sender->sent.back().payload.size(), 108U); // only start packets are stripped (RL-4)

    context.reject = true;
    handle(packet(Password{1, 4}));
    EXPECT_EQ(sender->sent.size(), 2U);

    auto bad = packet(Password{1, 5});
    bad[105] = 0xFF;
    handle(bad);
    EXPECT_EQ(sink.field("discarded", "reason"), "bad_code");

    // Not protected: forwarded unchecked, never stripped.
    handle(packet(Password{1, 6}, Mac{2, 0, 0, 0, 0, 9}));
    EXPECT_EQ(sender->sent.back().payload.size(), 108U);

    make("[relay]\nforward = 1.1.1.1:9\nprotect_mode = exclude\nprotect = 02:00:00:00:00:07\n"
         "[mac 02:00:00:00:00:08]\nstrip_password = no\n");
    context.reject = false;
    context.action = Action::start;
    handle(packet(Password{1, 7}, Mac{2, 0, 0, 0, 0, 8}));
    EXPECT_EQ(sender->sent.back().payload.size(), 108U);
    EXPECT_EQ(context.checked.back(), "02:00:00:00:00:08");
    handle(packet(Password{1, 8}));
    EXPECT_EQ(context.checked.back(), "02:00:00:00:00:08");
}

TEST_F(RelayTest, LoopRateAndDuplicates)
{
    make("[relay]\nforward = 1.1.1.1:9\nforward_rate = 1\nforward_burst = 2\ndedup_window = 2\n");
    NetInterface lo;
    lo.addresses = {{ipv4(127, 0, 0, 1), 8}};
    context.nics = {lo};
    handle(packet(std::nullopt), ipv4(127, 0, 0, 1), 5555);
    EXPECT_EQ(sink.field("discarded", "reason"), "loop");
    handle(packet(std::nullopt), ipv4(10, 0, 0, 2), 5555); // own port, other address: no loop
    handle(packet(std::nullopt), ipv4(10, 0, 0, 3), 4000);
    EXPECT_EQ(sink.field("discarded", "reason"), "duplicate");
    clock.unix += 3;
    handle(packet(std::nullopt), ipv4(10, 0, 0, 3), 4000);
    EXPECT_EQ(sender->sent.size(), 2U);

    handle(packet(Password{1, 1}), ipv4(10, 0, 0, 4));
    handle(packet(Password{1, 2}), ipv4(10, 0, 0, 4));
    handle(packet(Password{1, 3}), ipv4(10, 0, 0, 4));
    handle(packet(Password{1, 4}), ipv4(10, 0, 0, 4));
    EXPECT_EQ(sink.count("rate_limited"), 1U);
    EXPECT_EQ(sender->sent.size(), 4U);

    make("[relay]\nforward = 1.1.1.1:9\ndedup_window = 0\n");
    handle(packet(std::nullopt));
    handle(packet(std::nullopt));
    EXPECT_EQ(sender->sent.size(), 2U);
}

TEST_F(RelayTest, DedupMemoryIsBounded)
{
    make("[relay]\nforward = 1.1.1.1:9\nforward_rate = 100000\nforward_burst = 100000\n");
    for (std::uint32_t i = 1; i <= 1100; ++i) {
        handle(packet(Password{i, 1}), ipv4(10, 0, 0, 1));
    }
    handle(packet(Password{1, 1}), ipv4(10, 0, 0, 1)); // evicted: forwarded again
    EXPECT_EQ(sender->sent.size(), 1101U);
}

TEST_F(RelayTest, HostnamesAndSendFailures)
{
    make("[relay]\nforward = relay.example:4009\nforward = nowhere.example:9\n");
    handle(packet(std::nullopt));
    ASSERT_TRUE(loop.wait_posted());
    for (int i = 0; i < 50 && sink.count("forward_failed") == 0; ++i) {
        loop.wait_posted();
    }
    ASSERT_EQ(sender->sent.size(), 1U);
    EXPECT_EQ(sender->sent[0].ip, ipv4(10, 9, 9, 9));
    EXPECT_EQ(sink.count("forward_failed"), 1U);
    EXPECT_NE(sink.field("forward_failed", "error").find("nowhere.example"), std::string::npos);

    make("[relay]\nforward = 1.1.1.1:9\n");
    sender->fail = true;
    handle(packet(std::nullopt));
    EXPECT_EQ(sink.count("forward_failed"), 2U);

    // A resolution that ends after the relay is gone posts nothing.
    make("[relay]\nforward = relay.example:9\n");
    handle(packet(std::nullopt, Mac{2, 0, 0, 0, 0, 0x22}));
    relay.reset();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
}

TEST_F(RelayTest, ClaimsAndModuleCalls)
{
    make("[relay]\nforward = 1.1.1.1:9\nforward_unknown = no\nprotect_mode = include\nprotect = 02:00:00:00:00:07\n"
         "[mac 02:00:00:00:00:08]\nstrip_password = yes\n[mac 02:00:00:00:00:09]\nshutdown_delay = 5\n"
         "[mac 02:00:00:00:00:0a]\nforward = 2.2.2.2:9\n");
    EXPECT_EQ(relay->name(), "relay");
    const auto c = relay->claims(mac);
    ASSERT_TRUE(c);
    EXPECT_TRUE(c->raw);
    EXPECT_EQ(c->target, (Target{"02:00:00:00:00:07", "02:00:00:00:00:07", {mac}}));
    EXPECT_TRUE(relay->claims(Mac{2, 0, 0, 0, 0, 8}));
    EXPECT_FALSE(relay->claims(Mac{2, 0, 0, 0, 0, 9})); // delays only (RL-2)
    EXPECT_TRUE(relay->claims(Mac{2, 0, 0, 0, 0, 10}));
    EXPECT_FALSE(relay->claims(Mac{2, 0, 0, 0, 0, 11}));

    std::vector<std::optional<Claim>> asked;
    relay->ask(Mac{2, 0, 0, 0, 0, 9}, [&](std::optional<Claim> a) { asked.push_back(a); });
    relay->ask(Mac{2, 0, 0, 0, 0, 11}, [&](std::optional<Claim> a) { asked.push_back(a); });
    ASSERT_EQ(asked.size(), 2U);
    EXPECT_TRUE(asked[0]);
    EXPECT_FALSE(asked[1]);

    EXPECT_TRUE(relay->supports(c->target, Action::stop, false));
    std::optional<Outcome> outcome;
    relay->perform(c->target, mac, Request{}, [&](Outcome o) { outcome = o; });
    EXPECT_EQ(outcome->error->id, "err_raw_module");
    std::optional<Expected<std::vector<Target>>> list;
    relay->list([&](Expected<std::vector<Target>> l) { list = l; });
    EXPECT_TRUE((*list)->empty());
    std::string state;
    relay->state(c->target, [&](Expected<std::string> s) { state = *s; });
    EXPECT_EQ(state, "-");

    make("[relay]\nforward_unknown = yes\n");
    relay->ask(Mac{2, 0, 0, 0, 0, 11}, [&](std::optional<Claim> a) { asked.push_back(a); });
    EXPECT_FALSE(asked.back()); // nowhere to forward
}

TEST(RelayModule, Factory)
{
    FakeModuleHost host;
    EXPECT_EQ(make_relay_module(host)->name(), "relay");
}
