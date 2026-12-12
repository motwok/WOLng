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

#include "service/receiver.hpp"
#include "service/router.hpp"
#include "unit/fakes.hpp"

#include <gtest/gtest.h>

using namespace wolng;
using namespace wolng::test;

namespace {

const Mac mac1{0x02, 0, 0, 0, 0, 0x01};
const Mac mac2{0x02, 0, 0, 0, 0, 0x02};
const Mac mac3{0x02, 0, 0, 0, 0, 0x03};

class FakeModule : public Module {
public:
    explicit FakeModule(std::string name, bool own = false) : name_(std::move(name)), own_(own) {}
    ~FakeModule() override
    {
        if (destroyed != nullptr) {
            ++*destroyed;
        }
    }

    const std::string& name() const override { return name_; }
    bool own_delay() const override { return own_; }
    void configure(const ServiceConfig&) override { ++configured; }
    std::optional<Claim> claims(const Mac& mac) override
    {
        const auto it = owned.find(mac);
        return it == owned.end() ? std::nullopt : std::optional<Claim>(it->second);
    }
    void ask(const Mac& mac, std::function<void(std::optional<Claim>)> done) override
    {
        ++asked;
        if (async_ask) {
            asks.push_back(std::move(done));
            return;
        }
        const auto it = on_ask.find(mac);
        done(it == on_ask.end() ? std::nullopt : std::optional<Claim>(it->second));
    }
    bool supports(const Target&, Action action, bool) const override { return action != unsupported; }
    void perform(const Target& target, const Mac&, const Request& request, std::function<void(Outcome)> done) override
    {
        performed.push_back({target.id, request});
        if (sync) {
            done(outcome);
            return;
        }
        pending.push_back(std::move(done));
    }
    void handle(const Datagram& d, const PacketParse& parse, Event event) override
    {
        handled.push_back(parse.packet->mac);
        handled_events.push_back(event);
        if (on_handle) {
            on_handle(d, parse);
        }
    }
    void list(std::function<void(Expected<std::vector<Target>>)> done) override
    {
        if (list_error) {
            done(make_error("err_x"));
            return;
        }
        done(targets);
    }
    void state(const Target&, std::function<void(Expected<std::string>)> done) override { done(std::string("-")); }
    void stop() override
    {
        ++stopped;
        if (stop_log != nullptr) {
            stop_log->push_back(name_);
        }
    }

    void own(const Mac& mac, const std::string& id, bool raw = false)
    {
        owned[mac] = Claim{{id, id + "-name", {mac}}, raw};
    }
    void finish(Outcome o)
    {
        auto done = std::move(pending.front());
        pending.erase(pending.begin());
        done(std::move(o));
    }

    struct Call {
        std::string id;
        Request request;
    };
    std::map<Mac, Claim> owned;
    std::map<Mac, Claim> on_ask;
    bool async_ask = false;
    std::vector<std::function<void(std::optional<Claim>)>> asks;
    int asked = 0;
    int configured = 0;
    int stopped = 0;
    int* destroyed = nullptr;
    std::vector<std::string>* stop_log = nullptr;
    Action unsupported = static_cast<Action>(99);
    std::vector<Call> performed;
    std::vector<std::function<void(Outcome)>> pending;
    bool sync = false;
    Outcome outcome;
    std::vector<Mac> handled;
    std::vector<Event> handled_events;
    std::function<void(const Datagram&, const PacketParse&)> on_handle;
    std::vector<Target> targets;
    bool list_error = false;

private:
    std::string name_;
    bool own_;
};

struct Router : ::testing::Test {
    FakeModuleHost host;
    FakeModule* hyperv = nullptr;
    FakeModule* docker = nullptr;
    FakeModule* relay = nullptr;
    FakeModule* hostmod = nullptr;
    std::vector<FakeModule*> profiles;
    int profile_destroyed = 0;
    std::vector<std::string> profile_stops;
    ServiceConfig config = default_config();
    std::unique_ptr<ModuleRouter> router;

    Router()
    {
        std::vector<std::unique_ptr<Module>> list;
        for (auto [ptr, name, own] :
             {std::tuple{&hyperv, "hyperv", false}, std::tuple{&docker, "docker-container", false},
              std::tuple{&relay, "relay", false}, std::tuple{&hostmod, "host", true}}) {
            auto m = std::make_unique<FakeModule>(name, own);
            *ptr = m.get();
            list.push_back(std::move(m));
        }
        router = std::make_unique<ModuleRouter>(host, std::move(list), [this](ModuleHost&, const Profile& p) {
            auto m = std::make_unique<FakeModule>(p.name);
            m->destroyed = &profile_destroyed;
            m->stop_log = &profile_stops;
            profiles.push_back(m.get());
            return m;
        });
    }

    void packet(const Mac& mac, std::string_view reason = {})
    {
        Datagram d;
        d.source = ipv4(10, 0, 0, 1);
        d.source_port = 4000;
        PacketParse parse;
        parse.packet = Packet{mac, std::nullopt};
        parse.reason = reason;
        router->handle(d, parse, packet_event("discarded", d));
    }

    std::string reason() const { return host.sink.field("discarded", "reason"); }
};

Profile profile(const std::string& name, const std::string& list = "l")
{
    Profile p;
    p.name = name;
    p.list = list;
    return p;
}

} // namespace

TEST_F(Router, PriorityAndConflicts)
{
    EXPECT_EQ(router->names(), (ModuleNames{"command", "docker-container", "host", "hyperv", "relay"}));
    config.profiles = {profile("vbox")};
    router->configure(config);
    EXPECT_EQ(router->order(),
              (std::vector<std::pair<std::string, std::uint32_t>>{
                  {"host", 100}, {"hyperv", 80}, {"docker-container", 50}, {"vbox", 40}, {"relay", 0}}));
    EXPECT_EQ(hyperv->configured, 1);
    EXPECT_EQ(profiles[0]->configured, 1);

    hyperv->own(mac1, "hyperv:a");
    docker->own(mac1, "docker:b");
    hyperv->sync = true;
    packet(mac1);
    EXPECT_EQ(hyperv->performed.size(), 1U);
    EXPECT_EQ(host.sink.field("mac_conflict", "targets"), "hyperv:a,docker:b");
    packet(mac1);
    EXPECT_EQ(host.sink.count("mac_conflict"), 1U);
    router->changed();
    packet(mac1);
    EXPECT_EQ(host.sink.count("mac_conflict"), 2U);
    EXPECT_EQ(host.sink.field("executed", "name"), "hyperv:a-name");

    // Equal priority: the module name decides.
    config.priority["docker-container"] = 80;
    router->configure(config);
    docker->sync = true;
    packet(mac1);
    EXPECT_EQ(docker->performed.size(), 1U);
}

TEST_F(Router, ProfileInstances)
{
    config.profiles = {profile("a"), profile("b")};
    router->configure(config);
    ASSERT_EQ(profiles.size(), 2U);
    router->configure(config); // unchanged profiles keep their instance
    EXPECT_EQ(profiles.size(), 2U);
    EXPECT_EQ(profiles[0]->configured, 2);
    config.profiles = {profile("a", "other")};
    router->configure(config);
    ASSERT_EQ(profiles.size(), 3U);
    EXPECT_EQ(profile_stops, (std::vector<std::string>{"a", "b"}));
    EXPECT_EQ(profile_destroyed, 2);
    router.reset();
    EXPECT_EQ(profile_destroyed, 3);
}

TEST(RouterWithout, Profiles)
{
    FakeModuleHost host;
    ModuleRouter router(host, {}, {});
    EXPECT_TRUE(router.names().empty());
    ServiceConfig c = default_config();
    c.profiles = {profile("a")};
    router.configure(c);
    EXPECT_TRUE(router.order().empty());
}

TEST_F(Router, ChecksAndOutcomes)
{
    router->configure(config);
    hyperv->own(mac1, "hyperv:a");
    packet(mac1, "bad_code");
    EXPECT_EQ(reason(), "bad_code");
    EXPECT_EQ(host.sink.field("discarded", "target"), "hyperv:a");
    host.reject = true;
    packet(mac1);
    EXPECT_TRUE(hyperv->performed.empty());
    host.reject = false;
    hyperv->unsupported = Action::start;
    packet(mac1);
    EXPECT_EQ(reason(), "action_not_supported");
    hyperv->unsupported = static_cast<Action>(99);

    packet(mac1);
    packet(mac1); // queued behind the first job (MACH-4)
    EXPECT_EQ(hyperv->performed.size(), 1U);
    EXPECT_TRUE(hyperv->performed[0].request.with_totp);
    Outcome out;
    out.out = "hello";
    hyperv->finish(out);
    EXPECT_EQ(host.sink.field("command_output", "out"), "hello");
    ASSERT_EQ(hyperv->performed.size(), 2U);
    hyperv->finish(Outcome::unchanged("running"));
    EXPECT_EQ(host.sink.field("state_unchanged", "state"), "running");
    packet(mac1);
    hyperv->finish(Outcome::unchanged({}));
    EXPECT_EQ(host.sink.last("state_unchanged")->find("state"), nullptr);
    packet(mac1);
    auto failed = Outcome::failed(make_error("err_process_timeout", {"p"}), "timeout");
    failed.err = "boom";
    hyperv->finish(failed);
    EXPECT_EQ(host.sink.field("action_failed", "reason"), "timeout");
    EXPECT_EQ(host.sink.field("action_failed", "err"), "boom");
    packet(mac1);
    hyperv->finish(Outcome::failed(make_error("err_x")));
    EXPECT_EQ(host.sink.field("action_failed", "reason"), "");
    packet(mac1);
    hyperv->finish(Outcome::canceled());
    EXPECT_EQ(host.sink.count("pending_canceled"), 1U);
}

TEST_F(Router, RawClaims)
{
    router->configure(config);
    relay->own(mac2, "02:00:00:00:00:02", true);
    packet(mac2, "bad_code");
    EXPECT_EQ(relay->handled, std::vector<Mac>{mac2});
    EXPECT_TRUE(host.checked.empty());
}

TEST_F(Router, UnknownMacs)
{
    router->configure(config);
    packet(mac3, "bad_code");
    EXPECT_EQ(reason(), "bad_code");
    packet(mac3);
    EXPECT_EQ(reason(), "unknown_target");

    // A module answers later; the packet waits, then goes to the next module.
    hyperv->async_ask = true;
    docker->on_ask[mac3] = Claim{{"docker:c", "C", {mac3}}, false};
    docker->sync = true;
    packet(mac3);
    EXPECT_EQ(router->deferred_count(), 1U);
    EXPECT_EQ(docker->asked, 2);
    hyperv->asks[0](std::nullopt);
    EXPECT_EQ(router->deferred_count(), 0U);
    EXPECT_EQ(docker->performed.size(), 1U);

    // The later answer claims it.
    packet(mac3);
    hyperv->asks[1](Claim{{"hyperv:c", "C", {mac3}}, false});
    hyperv->sync = true;
    EXPECT_EQ(hyperv->performed.size(), 1U);

    // Over the limit: as if the module said no.
    for (std::size_t i = 0; i < max_deferred; ++i) {
        packet(mac3);
    }
    EXPECT_EQ(router->deferred_count(), max_deferred);
    packet(mac3);
    EXPECT_EQ(docker->performed.size(), 2U);
    hyperv->asks.back()(std::nullopt); // ignored
    EXPECT_EQ(docker->performed.size(), 2U);

    // After a reload, older answers are ignored.
    router->configure(config);
    EXPECT_EQ(router->deferred_count(), 0U);
    hyperv->asks[2](std::nullopt);
    EXPECT_EQ(docker->performed.size(), 2U);

    // After the end, too.
    packet(mac3);
    router->stop();
    hyperv->asks.back()(std::nullopt);
    EXPECT_EQ(docker->performed.size(), 2U);
}

TEST_F(Router, DelaysOfMachines)
{
    config.machine_shutdown_delay = 30;
    config.machine_restart_delay = 0;
    MacSettings own;
    own.mac = mac2;
    own.shutdown_delay = 0;
    config.macs.push_back(own);
    router->configure(config);
    hyperv->own(mac1, "hyperv:a");
    hyperv->own(mac2, "hyperv:b");

    host.action = Action::shutdown;
    packet(mac1);
    EXPECT_EQ(router->pending_count(), 1U);
    EXPECT_EQ(host.sink.field("pending_scheduled", "delay"), "30");
    packet(mac1); // replaces the pending action
    EXPECT_EQ(router->pending_count(), 1U);
    EXPECT_EQ(host.event_loop.timers.size(), 1U);
    host.event_loop.fire_timers();
    EXPECT_EQ(router->pending_count(), 0U);
    ASSERT_EQ(hyperv->performed.size(), 1U);
    EXPECT_EQ(hyperv->performed[0].request.action, Action::shutdown);
    EXPECT_EQ(hyperv->performed[0].request.delay.count(), 0);
    hyperv->finish(Outcome{});

    packet(mac2); // [mac] shutdown_delay = 0
    EXPECT_EQ(hyperv->performed.size(), 2U);
    hyperv->finish(Outcome{});
    host.action = Action::restart;
    packet(mac1); // restart_delay = 0
    EXPECT_EQ(hyperv->performed.size(), 3U);
    hyperv->finish(Outcome{});

    host.action = Action::shutdown;
    packet(mac1);
    host.action = Action::start;
    host.with_totp = false;
    packet(mac1);
    EXPECT_EQ(host.sink.field("state_unchanged", "state"), "pending");
    host.with_totp = true;
    packet(mac1);
    EXPECT_EQ(host.sink.field("pending_canceled", "canceled"), "shutdown");
    EXPECT_EQ(router->pending_count(), 0U);
    EXPECT_EQ(hyperv->performed.back().request.action, Action::start);
    hyperv->finish(Outcome{});

    host.action = Action::shutdown;
    packet(mac1);
    host.action = Action::stop;
    packet(mac1);
    EXPECT_EQ(host.sink.count("pending_canceled"), 2U);
    EXPECT_EQ(hyperv->performed.back().request.action, Action::stop);

    host.action = Action::shutdown;
    packet(mac1);
    router->stop();
    EXPECT_EQ(host.sink.count("pending_dropped"), 1U);
    EXPECT_EQ(hyperv->stopped, 1);
    hyperv->finish(Outcome{}); // after stop: ignored
    EXPECT_EQ(host.sink.count("executed"), 4U);
}

TEST_F(Router, DelaysOfTheHost)
{
    config.host_shutdown_delay = 45;
    config.host_restart_delay = 0;
    MacSettings own;
    own.mac = mac2;
    own.restart_delay = 5;
    config.macs.push_back(own);
    router->configure(config);
    hostmod->own(mac1, "host");
    hostmod->own(mac2, "host");
    hostmod->sync = true;

    host.action = Action::shutdown;
    packet(mac1);
    ASSERT_EQ(hostmod->performed.size(), 1U);
    EXPECT_EQ(hostmod->performed[0].request.delay.count(), 45);
    EXPECT_EQ(host.sink.field("pending_scheduled", "delay"), "45");
    EXPECT_EQ(router->pending_count(), 0U);
    host.action = Action::restart;
    packet(mac1);
    EXPECT_EQ(hostmod->performed[1].request.delay.count(), 0);
    EXPECT_EQ(host.sink.count("executed"), 1U);
    packet(mac2);
    EXPECT_EQ(hostmod->performed[2].request.delay.count(), 5);
    host.action = Action::start;
    packet(mac1);
    EXPECT_EQ(hostmod->performed[3].request.delay.count(), 0);
}

TEST_F(Router, DestructorCancelsTimers)
{
    config.machine_shutdown_delay = 30;
    router->configure(config);
    hyperv->own(mac1, "hyperv:a");
    host.action = Action::shutdown;
    packet(mac1);
    EXPECT_EQ(host.event_loop.timers.size(), 1U);
    router.reset();
    EXPECT_TRUE(host.event_loop.timers.empty());
}

namespace {

struct Inject : Router {
    std::vector<std::pair<Mac, std::string>> member_checks;
    bool member_reject = false;
    Injection in;

    Inject()
    {
        router->configure(config);
        router->set_member_check(
            [this](const Packet& packet, const VerifyResult& origin, const std::string& id, Event& event) {
                member_checks.emplace_back(packet.mac, id);
                event.add("target", id);
                return member_reject ? std::nullopt : std::optional<VerifyResult>(origin);
            });
        in.datagram.source = ipv4(10, 0, 0, 1);
        in.datagram.source_port = 4000;
        in.packet = Packet{mac3, Password{7, 123456}};
        in.result.kind = VerifyResult::Kind::accepted;
        in.result.action = Action::stop;
        in.result.with_totp = true;
        in.via = "multiplex:g";
    }
};

} // namespace

TEST_F(Inject, ByMacAndByName)
{
    hyperv->own(mac1, "hyperv:a");
    hyperv->sync = true;
    docker->targets = {Target{"docker:web", "web", {mac2}}, Target{"docker:dup", "dup", {}},
                       Target{"docker:nomac", "nomac", {}}};
    docker->sync = true;
    hyperv->targets = {Target{"hyperv:dup", "dup", {mac1}}};
    relay->list_error = true;
    router->inject({"02:00:00:00:00:01", "web", "nothing", "dup", "nomac"}, in);
    ASSERT_EQ(hyperv->performed.size(), 1U);
    EXPECT_EQ(hyperv->performed[0].id, "hyperv:a");
    EXPECT_EQ(hyperv->performed[0].request.action, Action::stop);
    EXPECT_EQ(hyperv->performed[0].request.source, in.datagram.source);
    ASSERT_EQ(docker->performed.size(), 2U);
    EXPECT_EQ(docker->performed[0].id, "docker:web");
    EXPECT_EQ(docker->performed[1].id, "docker:nomac");
    EXPECT_EQ(member_checks, (std::vector<std::pair<Mac, std::string>>{
                                 {mac1, "hyperv:a"}, {mac2, "docker:web"}, {mac3, "docker:nomac"}}));
    EXPECT_EQ(host.sink.field("executed", "via"), "multiplex:g");
    EXPECT_EQ(host.sink.field("executed", "src"), "10.0.0.1:4000");
    EXPECT_EQ(host.sink.count("discarded"), 2U);
    EXPECT_EQ(host.sink.events[2].name, "discarded");
    EXPECT_EQ(*host.sink.events[2].find("reason"), "member_unknown");
    EXPECT_EQ(*host.sink.events[2].find("target"), "nothing");
    EXPECT_EQ(host.sink.field("discarded", "reason"), "member_ambiguous");
    EXPECT_EQ(host.sink.field("discarded", "candidates"), "hyperv:dup,docker:dup");
    EXPECT_TRUE(host.checked.empty());

    member_reject = true;
    router->inject({"web"}, in);
    EXPECT_EQ(docker->performed.size(), 2U);
}

TEST_F(Inject, RawAndUnknownMacs)
{
    relay->own(mac3, "ext", true);
    relay->targets = {Target{"ext", "ext", {mac3}}};
    router->inject({"02:00:00:00:00:03", "ext"}, in);
    ASSERT_EQ(relay->handled, (std::vector<Mac>{mac3, mac3}));
    EXPECT_EQ(*relay->handled_events[0].find("via"), "multiplex:g");
    EXPECT_TRUE(member_checks.empty());

    // An unknown MAC is asked for like a received packet.
    docker->async_ask = true;
    docker->sync = true;
    router->inject({"02:00:00:00:00:02"}, in);
    ASSERT_EQ(docker->asks.size(), 1U);
    docker->asks[0](Claim{{"docker:b", "b", {mac2}}, false});
    EXPECT_EQ(member_checks, (std::vector<std::pair<Mac, std::string>>{{mac2, "docker:b"}}));
    EXPECT_EQ(docker->performed.size(), 1U);
}

TEST_F(Inject, DepthIsLimited)
{
    relay->own(mac3, "ext", true);
    relay->on_handle = [this](const Datagram&, const PacketParse&) { router->inject({"02:00:00:00:00:03"}, in); };
    router->inject({"02:00:00:00:00:03"}, in);
    EXPECT_EQ(relay->handled.size(), static_cast<std::size_t>(max_inject_depth));
    EXPECT_EQ(host.sink.field("discarded", "reason"), "loop");
    EXPECT_EQ(host.sink.field("discarded", "target"), "02:00:00:00:00:03");

    relay->handled.clear();
    relay->on_handle = [this](const Datagram& d, const PacketParse& parse) {
        router->receive(d, parse, packet_event("discarded", d));
    };
    Datagram d;
    PacketParse parse;
    parse.packet = Packet{mac3, std::nullopt};
    router->receive(d, parse, packet_event("discarded", d));
    EXPECT_EQ(relay->handled.size(), static_cast<std::size_t>(max_inject_depth));
    EXPECT_EQ(host.sink.count("discarded"), 2U);
}
