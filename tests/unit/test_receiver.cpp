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
#include "service/receiver.hpp"
#include "unit/fakes.hpp"

#include <gtest/gtest.h>

using namespace wolng;
using namespace wolng::test;

namespace {

const Mac host_mac{0x02, 0, 0, 0, 0, 0x31};
const Mac other_mac{0x02, 0, 0, 0, 0, 0x77};

class ThrowingHmac : public HmacSha1 {
public:
    Sha1Digest compute(std::span<const std::uint8_t>, std::span<const std::uint8_t>) const override
    {
        throw CryptoError("broken");
    }
};

// A raw module like the relay: claims one MAC and answers every unknown one (MOD-4).
class FakeRaw : public Module {
public:
    explicit FakeRaw(ModuleHost& host) : host_(host) {}
    const std::string& name() const override { return name_; }
    void configure(const ServiceConfig&) override { ++configured; }
    std::optional<Claim> claims(const Mac& mac) override
    {
        return mac == claimed ? std::optional<Claim>(Claim{{"ext", "ext", {mac}}, true}) : std::nullopt;
    }
    void ask(const Mac&, std::function<void(std::optional<Claim>)> done) override
    {
        done(Claim{{"ext", "ext", {}}, true});
    }
    bool supports(const Target&, Action, bool) const override { return true; }
    void perform(const Target&, const Mac&, const Request&, std::function<void(Outcome)>) override {}
    void handle(const Datagram& d, const PacketParse& parse, Event event) override
    {
        ++handled;
        last_reason = std::string(parse.reason);
        if (parse.valid()) {
            result = host_.check(d, *parse.packet, "ext", event);
        }
    }
    void list(std::function<void(Expected<std::vector<Target>>)>) override {}
    void state(const Target&, std::function<void(Expected<std::string>)>) override {}

    int configured = 0;
    int handled = 0;
    std::string last_reason;
    std::optional<VerifyResult> result;
    Mac claimed{};

private:
    ModuleHost& host_;
    std::string name_ = "relay";
};

struct Fixture : ::testing::Test {
    FakeClock clock;
    FakeLoop loop;
    FakeNetwork network;
    FakeStore store;
    FakeHost host;
    CaptureSink sink;
    Logger log{sink, Level::debug};
    FakeListener* listener = nullptr;
    FakeRaw* ext = nullptr;
    std::unique_ptr<Receiver> receiver;
    const HmacSha1* hmac = &system_hmac();
    std::optional<std::chrono::seconds> startup_window = std::chrono::seconds(0);

    void SetUp() override
    {
        NetInterface eth;
        eth.index = 2;
        eth.name = "eth0";
        eth.alias = "{GUID}";
        eth.mac = Mac{0x02, 0, 0, 0, 0, 0x99};
        eth.addresses = {{ipv4(192, 168, 1, 10), 24}, {*parse_ip("fe80::1"), 64}};
        NetInterface lo;
        lo.index = 1;
        lo.name = "lo";
        lo.loopback = true;
        lo.mac = Mac{};
        lo.addresses = {{ipv4(127, 0, 0, 1), 8}};
        network.list = {eth, lo};
        store.keys = "[key 7]\nsecret = " + std::string(test_key_b32) + "\n";
        store.targets = "[target host]\nkeyids = 7\n[target ext]\nkeyids = 7\n";
        store.config = "[general]\nlog_level = debug\n[host]\nmac = 02:00:00:00:00:31\nshutdown_delay = 30\n"
                       "[mac 02:00:00:00:00:31]\nrestart_delay = 5\n";
    }

    ReceiverDeps deps_for(bool with_extension)
    {
        ReceiverDeps deps;
        deps.log = &log;
        deps.clock = &clock;
        deps.loop = &loop;
        deps.network = &network;
        deps.store = &store;
        deps.hmac = hmac;
        deps.modules = {
            [this](ModuleHost& h) { return std::make_unique<HostModule>(h, host, [] { return std::string("pc"); }); }};
        if (with_extension) {
            deps.modules.push_back([this](ModuleHost& h) {
                auto m = std::make_unique<FakeRaw>(h);
                ext = m.get();
                return m;
            });
        }
        deps.startup_window = startup_window;
        deps.make_listener = [this](std::function<void(const Datagram&)>) {
            auto l = std::make_unique<FakeListener>();
            listener = l.get();
            return l;
        };
        return deps;
    }

    void make(bool with_extension = false) { receiver = std::make_unique<Receiver>(deps_for(with_extension)); }

    Datagram datagram(const Mac& mac, std::optional<Action> action, std::uint16_t port = 9, std::int64_t offset = 0)
    {
        Packet p{mac, std::nullopt};
        if (action) {
            p.password = Password{7, action_code(system_hmac(), test_key(), time_step(clock.unix + offset), *action)};
        }
        Datagram d;
        d.payload = build_packet(p);
        d.source = ipv4(192, 168, 1, 50);
        d.source_port = 40000;
        d.destination = ipv4(192, 168, 1, 10);
        d.interface_index = 2;
        d.local_port = port;
        return d;
    }
};

} // namespace

TEST_F(Fixture, StartsAndStops)
{
    make();
    ASSERT_TRUE(receiver->start());
    EXPECT_EQ(receiver->endpoints(), (std::vector<std::string>{"9/IPv4", "9/IPv6"}));
    EXPECT_EQ(sink.field("started", "endpoints"), "9/IPv4,9/IPv6");
    EXPECT_EQ(receiver->interfaces().size(), 2U);
    EXPECT_EQ(receiver->router().names(), (ModuleNames{"host"}));
    EXPECT_EQ(receiver->config().host_macs, std::vector<Mac>{host_mac});
    receiver->stop();
    receiver->stop();
    EXPECT_TRUE(network.stopped);
    EXPECT_TRUE(listener->opened.empty());
    EXPECT_EQ(sink.count("stopped"), 1U);
}

TEST_F(Fixture, StartFailures)
{
    store.untrusted = true;
    make();
    EXPECT_FALSE(receiver->start());
    EXPECT_EQ(sink.count("not_trusted"), 1U);

    store.untrusted = false;
    store.fail_read = true;
    make();
    EXPECT_FALSE(receiver->start());
    EXPECT_EQ(sink.count("config_invalid"), 4U);

    store.fail_read = false;
    store.config = "[general]\nfoo = 1\nbad line\n";
    store.keys = "[key 1]\n";
    make();
    EXPECT_FALSE(receiver->start());

    store.config = "[general]\nlisten = 9\n";
    store.keys = "";
    make();
    listener = nullptr;
    receiver.reset();
    make();
    // All sockets fail.
    receiver = nullptr;
    auto deps = deps_for(false);
    deps.make_listener = [](std::function<void(const Datagram&)>) {
        auto l = std::make_unique<FakeListener>();
        l->fail = {{9, Family::v4}, {9, Family::v6}};
        return l;
    };
    receiver = std::make_unique<Receiver>(deps);
    EXPECT_EQ(receiver->start().error().id, "err_no_socket");
    EXPECT_EQ(sink.count("listen_failed"), 2U);

    store.fail_watch = true;
    make();
    EXPECT_FALSE(receiver->start());
}

TEST_F(Fixture, NetworkMonitorAndRebind)
{
    network.fail_start = true;
    network.fail_list = true;
    make();
    ASSERT_TRUE(receiver->start(Level::warn));
    EXPECT_EQ(log.level(), Level::warn);
    EXPECT_EQ(sink.count("listen_failed"), 1U);
    EXPECT_TRUE(receiver->interfaces().empty());

    network.fail_start = false;
    network.fail_list = false;
    store.config = "[general]\nlisten = 9\nlisten = 7 @ 10.0.0.0/8\nlisten = 8 @ ::1\n";
    make();
    listener = nullptr;
    receiver.reset();
    make();
    ASSERT_TRUE(receiver->start());
    EXPECT_TRUE(listener->is_open(7, Family::v4));
    EXPECT_FALSE(listener->is_open(7, Family::v6));
    EXPECT_TRUE(listener->is_open(8, Family::v6));

    NetInterface extra;
    extra.index = 3;
    extra.mac = Mac{0x02, 0, 0, 0, 0, 0x55};
    network.list.push_back(extra);
    listener->fail = {{7, Family::v4}};
    listener->opened.erase({7, Family::v4});
    network.on_change();
    EXPECT_EQ(receiver->interfaces().size(), 3U);
    EXPECT_EQ(sink.count("listen_changed"), 1U);
    EXPECT_EQ(sink.count("listen_failed"), 2U);
    network.fail_list = true;
    network.on_change();
    EXPECT_EQ(sink.count("listen_failed"), 2U); // already failed: not logged again
    EXPECT_EQ(sink.count("listen_changed"), 2U);

    store.config += "rebind = no\n";
    receiver->reload();
    network.on_change();
    EXPECT_EQ(sink.count("listen_changed"), 2U);
}

TEST_F(Fixture, HostActions)
{
    make();
    ASSERT_TRUE(receiver->start());
    receiver->handle(datagram(host_mac, Action::shutdown));
    ASSERT_EQ(host.scheduled.size(), 1U);
    EXPECT_EQ(host.scheduled[0].action, Action::shutdown);
    EXPECT_EQ(host.scheduled[0].delay, 30U);
    EXPECT_EQ(host.scheduled[0].message, "WOLng: shutdown requested by 192.168.1.50");
    EXPECT_EQ(sink.field("pending_scheduled", "due"), "2023-11-14T22:13:50Z");
    EXPECT_EQ(sink.field("verified", "offset"), "0");

    receiver->handle(datagram(host_mac, Action::restart));
    EXPECT_EQ(host.scheduled[1].delay, 5U);
    EXPECT_EQ(host.scheduled[1].message, "WOLng: restart requested by 192.168.1.50");

    receiver->handle(datagram(host_mac, Action::shutdown_now));
    EXPECT_EQ(host.scheduled[2].delay, 0U);
    EXPECT_EQ(host.scheduled[2].action, Action::shutdown);
    EXPECT_EQ(sink.count("executed"), 1U);

    receiver->handle(datagram(host_mac, Action::start, 9, 30));
    EXPECT_EQ(sink.count("pending_canceled"), 1U);
    EXPECT_EQ(sink.field("verified", "offset"), "1");
    host.cancel_result = false;
    receiver->handle(datagram(host_mac, Action::start));
    EXPECT_EQ(sink.count("state_unchanged"), 1U);
    host.cancel_result = make_error("err_system", {"Abort", "x"});
    clock.unix += 60; // a new code, not a replay (CHK-8)
    receiver->handle(datagram(host_mac, Action::start));
    EXPECT_EQ(sink.count("action_failed"), 1U);

    host.schedule_result = make_error("err_system", {"shutdown", "x"});
    receiver->handle(datagram(host_mac, Action::shutdown));
    EXPECT_EQ(sink.count("action_failed"), 2U);

    for (auto a : {Action::stop, Action::reset}) {
        receiver->handle(datagram(host_mac, a));
    }
    store.targets = "[target host]\nkeyids = 7\nstart_without_totp = yes\n";
    receiver->reload();
    receiver->handle(datagram(host_mac, std::nullopt));
    EXPECT_EQ(sink.count("discarded"), 3U);
    EXPECT_EQ(sink.field("discarded", "reason"), "action_not_supported");
    EXPECT_EQ(host.cancels, 3);
}

TEST_F(Fixture, HostDelaysWithoutOverride)
{
    store.config = "[host]\nmac = 02:00:00:00:00:31\nrestart_delay = 12\n";
    make();
    ASSERT_TRUE(receiver->start());
    receiver->handle(datagram(host_mac, Action::restart));
    receiver->handle(datagram(host_mac, Action::shutdown));
    EXPECT_EQ(host.scheduled[0].delay, 12U);
    EXPECT_EQ(host.scheduled[1].delay, 60U);
}

TEST_F(Fixture, Discards)
{
    make();
    ASSERT_TRUE(receiver->start());
    auto d = datagram(host_mac, Action::shutdown);
    d.payload.resize(50);
    receiver->handle(d);
    EXPECT_EQ(sink.field("discarded", "reason"), "bad_length");

    d = datagram(host_mac, Action::shutdown);
    d.payload[105] = 0xFF; // code >= 10^6
    receiver->handle(d);
    EXPECT_EQ(sink.field("discarded", "reason"), "bad_code");

    receiver->handle(datagram(other_mac, Action::shutdown));
    EXPECT_EQ(sink.field("discarded", "reason"), "unknown_target");
    d = datagram(other_mac, Action::shutdown);
    d.payload[105] = 0xFF;
    receiver->handle(d);
    EXPECT_EQ(sink.field("discarded", "reason"), "bad_code");

    receiver->handle(datagram(host_mac, std::nullopt));
    EXPECT_EQ(sink.field("discarded", "reason"), "totp_required");

    receiver->handle(datagram(host_mac, Action::shutdown, 9, 3600));
    EXPECT_EQ(sink.field("discarded", "reason"), "code_invalid");
}

TEST_F(Fixture, AmbiguousAndCryptoFailure)
{
    class ZeroHmac : public HmacSha1 {
    public:
        Sha1Digest compute(std::span<const std::uint8_t>, std::span<const std::uint8_t>) const override { return {}; }
    } zero;
    hmac = &zero;
    make();
    ASSERT_TRUE(receiver->start());
    auto d = datagram(host_mac, Action::shutdown);
    d.payload = build_packet(Packet{host_mac, Password{7, 0}});
    receiver->handle(d);
    EXPECT_EQ(sink.count("ambiguous"), 1U);

    ThrowingHmac broken;
    hmac = &broken;
    make();
    ASSERT_TRUE(receiver->start());
    receiver->handle(d);
    EXPECT_EQ(sink.field("action_failed", "error"), "broken");
}

TEST_F(Fixture, RateLimits)
{
    store.config += "[general]\nmax_failures_per_minute = 2\nmax_failures_total_per_minute = 3\n";
    make();
    ASSERT_TRUE(receiver->start());
    const auto bad = datagram(host_mac, Action::shutdown, 9, 3600);
    receiver->handle(bad);
    receiver->handle(bad);
    receiver->handle(bad);
    receiver->handle(bad);
    EXPECT_EQ(sink.count("rate_limited"), 1U);
    EXPECT_EQ(sink.field("rate_limited", "src"), "192.168.1.50");
    // No HMAC for rate-limited packets; plain packets are not limited.
    receiver->handle(datagram(host_mac, std::nullopt));
    EXPECT_EQ(sink.field("discarded", "reason"), "totp_required");

    auto other = bad;
    other.source = ipv4(192, 168, 1, 51);
    receiver->handle(other);
    receiver->handle(other);
    EXPECT_EQ(sink.count("rate_limited"), 2U);
    EXPECT_EQ(sink.field("rate_limited", "src"), "*");
}

TEST_F(Fixture, BindingFilter)
{
    store.config = "[general]\nlisten = 9 @ 192.168.1.10\nlisten = 10 @ eth0\nlisten = 11 @ 2\n"
                   "listen = 12 @ 192.168.1.0/24\nlisten = 13 @ {GUID}\nlisten = 14 @ 10.0.0.0/8\n"
                   "[host]\nmac = 02:00:00:00:00:31\n";
    make();
    ASSERT_TRUE(receiver->start());
    const auto count = [this] { return sink.count("discarded"); };
    auto send = [this](std::uint16_t port, IpAddress dst, std::uint32_t index) {
        auto d = datagram(host_mac, std::nullopt, port);
        d.destination = dst;
        d.interface_index = index;
        receiver->handle(d);
    };
    std::size_t n = count();
    send(9, ipv4(192, 168, 1, 10), 2);
    EXPECT_EQ(count(), ++n);
    send(9, ipv4(255, 255, 255, 255), 2); // broadcast on the interface of the address
    EXPECT_EQ(count(), ++n);
    send(9, ipv4(192, 168, 1, 255), 2); // directed broadcast
    EXPECT_EQ(count(), ++n);
    send(9, ipv4(192, 168, 1, 255), 1); // directed broadcast of another interface
    EXPECT_EQ(count(), n);
    send(9, ipv4(255, 255, 255, 255), 1); // broadcast on an interface without the address
    EXPECT_EQ(count(), n);
    send(9, ipv4(10, 1, 1, 1), 2);
    EXPECT_EQ(count(), n);
    send(9, *parse_ip("fe80::1"), 2);
    EXPECT_EQ(count(), n);
    send(10, ipv4(1, 2, 3, 4), 2);
    EXPECT_EQ(count(), ++n);
    send(10, ipv4(1, 2, 3, 4), 1);
    EXPECT_EQ(count(), n);
    send(11, ipv4(1, 2, 3, 4), 2);
    EXPECT_EQ(count(), ++n);
    send(11, ipv4(1, 2, 3, 4), 3);
    EXPECT_EQ(count(), n);
    send(12, ipv4(192, 168, 1, 99), 1);
    EXPECT_EQ(count(), ++n);
    send(12, ipv4(255, 255, 255, 255), 2);
    EXPECT_EQ(count(), ++n);
    send(12, ipv4(255, 255, 255, 255), 1);
    EXPECT_EQ(count(), n);
    send(12, ipv4(10, 0, 0, 1), 2);
    EXPECT_EQ(count(), n);
    send(13, ipv4(1, 2, 3, 4), 2);
    EXPECT_EQ(count(), ++n);
    send(14, ipv4(255, 255, 255, 255), 2);
    EXPECT_EQ(count(), n);
    send(99, ipv4(192, 168, 1, 10), 2);
    EXPECT_EQ(count(), n);
}

TEST_F(Fixture, ReloadDebouncedAndInvalidKeepsOld)
{
    make();
    ASSERT_TRUE(receiver->start());
    store.on_change();
    store.on_change();
    EXPECT_EQ(loop.timers.size(), 1U);
    EXPECT_EQ(loop.timers.begin()->second.first, std::chrono::milliseconds(1000));
    loop.fire_timers();
    EXPECT_EQ(sink.field("config_reloaded", "sections"), "-");

    store.config += "[general]\nlisten = 4000\n";
    store.targets = "[target host]\nkeyids = 7\nstart_without_totp = yes\n";
    store.keys += "comment = new\n";
    receiver->reload();
    EXPECT_EQ(sink.field("config_reloaded", "sections"), "general,targets,keys");
    EXPECT_EQ(receiver->endpoints(), (std::vector<std::string>{"4000/IPv4", "4000/IPv6"}));
    EXPECT_FALSE(listener->is_open(9, Family::v4));

    store.keys = "[key 7]\nsecret = MFRGGZDFMZTWQ2LK\n";
    receiver->reload();
    EXPECT_EQ(sink.field("config_reloaded", "sections"), "keys");
    store.keys = "[key 8]\nsecret = MFRGGZDFMZTWQ2LK\n";
    receiver->reload();
    EXPECT_EQ(sink.field("config_reloaded", "sections"), "keys");
    store.keys = "";
    receiver->reload();
    EXPECT_EQ(sink.field("config_reloaded", "sections"), "keys");

    store.config = "[general]\nlisten = x\n";
    receiver->reload();
    EXPECT_EQ(sink.count("config_invalid"), 1U);
    EXPECT_EQ(receiver->endpoints(), (std::vector<std::string>{"4000/IPv4", "4000/IPv6"}));

    store.on_change();
    receiver.reset(); // pending timer canceled
    EXPECT_TRUE(loop.timers.empty());
}

TEST_F(Fixture, ExtensionAndAmbiguousTarget)
{
    make(true);
    ASSERT_TRUE(receiver->start());
    EXPECT_EQ(ext->configured, 1);
    receiver->handle(datagram(other_mac, Action::stop));
    EXPECT_EQ(ext->handled, 1);
    ASSERT_TRUE(ext->result);
    EXPECT_EQ(ext->result->action, Action::stop);

    auto d = datagram(other_mac, Action::stop);
    d.payload[102] = 0;
    d.payload[103] = 0;
    d.payload[104] = 0;
    receiver->handle(d);
    EXPECT_EQ(ext->last_reason, "bad_keyid");

    // Both claim: the host has the higher priority (MOD-3).
    ext->claimed = host_mac;
    receiver->handle(datagram(host_mac, Action::shutdown));
    EXPECT_EQ(sink.field("mac_conflict", "targets"), "host,ext");
    EXPECT_EQ(host.scheduled.size(), 1U);
    receiver->changed();

    store.config = "[host]\nenabled = no\nmac = 02:00:00:00:00:31\n";
    receiver->reload();
    EXPECT_EQ(sink.count("config_invalid"), 0U);
    receiver->handle(datagram(host_mac, Action::stop));
    EXPECT_EQ(ext->handled, 3);
}

TEST_F(Fixture, SecretsAndUnusedSections)
{
    store.secrets = "[secret api]\nvalue = abc\n";
    store.config += "[relay]\nforward = 1.1.1.1:9\n[priority]\nrelay = 5\n";
    make();
    ASSERT_TRUE(receiver->start());
    EXPECT_EQ(sink.count("section_unused"), 2U);
    EXPECT_EQ(sink.last("section_unused")->level, Level::warn);
    const auto s = receiver->secret("api");
    ASSERT_TRUE(s);
    EXPECT_EQ(std::string(s->bytes().begin(), s->bytes().end()), "abc");
    EXPECT_FALSE(receiver->secret("other"));

    store.secrets = "[secret bad/name]\nvalue = x\n";
    receiver->reload();
    EXPECT_EQ(sink.count("config_invalid"), 1U);
}

TEST(ReceiverHelpers, EndpointText)
{
    EXPECT_EQ(endpoint_text(ipv4(1, 2, 3, 4), 9), "1.2.3.4:9");
    EXPECT_EQ(endpoint_text(*parse_ip("::1"), 9), "[::1]:9");
    Datagram d;
    d.source = ipv4(1, 2, 3, 4);
    d.source_port = 5;
    EXPECT_EQ(*packet_event("x", d).find("src"), "1.2.3.4:5");
}

TEST_F(Fixture, ReplayProtection)
{
    startup_window = std::nullopt;
    make(true);
    ASSERT_TRUE(receiver->start());
    receiver->handle(datagram(other_mac, Action::stop));
    EXPECT_FALSE(ext->result);
    EXPECT_EQ(sink.field("discarded", "reason"), "startup_window");
    receiver->handle(datagram(other_mac, std::nullopt));
    EXPECT_EQ(sink.field("discarded", "reason"), "totp_required");
    clock.unix += 89;
    receiver->handle(datagram(other_mac, Action::stop));
    EXPECT_EQ(sink.field("discarded", "reason"), "startup_window");
    // Reloading keeps the window and the memory.
    store.config += "[general]\ntotp_window = 0\n";
    receiver->reload();
    clock.unix += 1;
    const auto d = datagram(other_mac, Action::stop);
    receiver->handle(d);
    ASSERT_TRUE(ext->result);
    // Repeats are no failed attempts: no rate limit after 20.
    for (int i = 0; i < 20; ++i) {
        ext->result.reset();
        receiver->handle(d);
        EXPECT_FALSE(ext->result);
    }
    EXPECT_EQ(sink.field("discarded", "reason"), "replayed");
    EXPECT_EQ(sink.count("rate_limited"), 0U);
    receiver->handle(datagram(other_mac, Action::restart));
    EXPECT_TRUE(ext->result);
    // Kept for (2w+1)*30 s with w = 0.
    clock.unix += 29;
    receiver->handle(d);
    EXPECT_EQ(sink.field("discarded", "reason"), "replayed");
}

TEST_F(Fixture, InjectedPackets)
{
    store.targets = "[target host]\nkeyids = 7\n";
    make();
    ASSERT_TRUE(receiver->start());
    Injection in;
    in.datagram = datagram(other_mac, Action::shutdown);
    in.packet = Packet{other_mac, Password{7, 111111}};
    in.result.kind = VerifyResult::Kind::accepted;
    in.result.action = Action::shutdown;
    in.result.with_totp = true;
    in.via = "multiplex:g";
    receiver->inject({"pc"}, in);
    EXPECT_EQ(sink.field("pending_scheduled", "target"), "host");
    EXPECT_EQ(sink.field("pending_scheduled", "via"), "multiplex:g");
    EXPECT_EQ(sink.field("pending_scheduled", "action"), "shutdown");
    EXPECT_EQ(sink.field("pending_scheduled", "mac"), "02:00:00:00:00:31");
    receiver->inject({"host"}, in);
    EXPECT_EQ(sink.field("discarded", "reason"), "replayed");
    in.packet.password->keyid = 8;
    receiver->inject({"host"}, in);
    EXPECT_EQ(sink.field("discarded", "reason"), "key_not_granted");
    EXPECT_EQ(sink.count("rate_limited"), 0U);

    in.packet.password.reset();
    in.result.with_totp = false;
    in.result.action = Action::start;
    receiver->inject({"host"}, in);
    EXPECT_EQ(sink.field("discarded", "reason"), "totp_required");
    store.targets = "[target host]\nkeyids = 7\nstart_without_totp = yes\n";
    receiver->reload();
    receiver->inject({"host"}, in);
    // The host starts only with a password (CHK-7); the grant passed.
    EXPECT_EQ(sink.field("discarded", "reason"), "action_not_supported");
    EXPECT_EQ(sink.field("discarded", "action"), "start");
    store.targets = "";
    receiver->reload();
    receiver->inject({"host"}, in);
    EXPECT_EQ(sink.field("discarded", "reason"), "totp_required");
}

TEST_F(Fixture, ReceivedFromAModule)
{
    make();
    ASSERT_TRUE(receiver->start());
    Datagram bad;
    bad.payload = {1, 2, 3};
    receiver->receive(bad);
    EXPECT_EQ(sink.field("discarded", "reason"), "bad_length");
    // Not filtered by the bindings (NET-2): another port is fine.
    receiver->receive(datagram(host_mac, Action::restart, 4009));
    EXPECT_EQ(sink.field("pending_scheduled", "action"), "restart");
}
