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

#include "sdk/machines.hpp"
#include "unit/fakes.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <thread>

using namespace wolng;
using namespace wolng::test;

namespace {

const Mac mac1{0x02, 0, 0, 0, 0, 0x01};
const Mac mac2{0x02, 0, 0, 0, 0, 0x02};
const Mac mac3{0x02, 0, 0, 0, 0, 0x03};

class FakePlatform : public MachinePlatform {
public:
    explicit FakePlatform(std::string name, bool named = false) : name_(std::move(name)), named_(named) {}
    const std::string& name() const override { return name_; }
    bool named() const override { return named_; }
    bool supports(const Machine&, Action a) const override { return a != Action::reset; }
    void load(std::function<void(Expected<std::vector<Machine>>)> done) override { loads.push_back(std::move(done)); }
    void perform(const Machine& m, const Mac& mac, Action a, std::function<void(Outcome)> done) override
    {
        performed.push_back({m, mac, a});
        done(Outcome{});
    }
    void state(const Machine& m, std::function<void(Expected<std::string>)> done) override { done(m.id + "-on"); }

    void finish_load(Expected<std::vector<Machine>> r)
    {
        auto done = std::move(loads.front());
        loads.erase(loads.begin());
        done(std::move(r));
    }

    struct Call {
        Machine machine;
        Mac mac;
        Action action;
    };
    std::vector<std::function<void(Expected<std::vector<Machine>>)>> loads;
    std::vector<Call> performed;

private:
    std::string name_;
    bool named_;
};

struct MachineModuleTest : ::testing::Test {
    FakeModuleHost host;
    std::shared_ptr<FakePlatform> platform = std::make_shared<FakePlatform>("a", true);
    int built = 0;
    ServiceConfig config = default_config();
    std::unique_ptr<MachineModule> module = std::make_unique<MachineModule>(
        "mod-a", host,
        [this](const ServiceConfig& c) -> std::shared_ptr<MachinePlatform> {
            ++built;
            return c.docker_enabled.value_or(true) ? platform : nullptr;
        },
        [](const ServiceConfig& c) { return std::to_string(c.docker_enabled.value_or(true)); });

    void start(std::vector<Machine> machines = {{"m1", "One", {mac1}}})
    {
        module->configure(config);
        platform->finish_load(std::move(machines));
    }
};

} // namespace

namespace {

class NativeFake : public NativeBackend {
public:
    Expected<std::vector<Machine>> list() override { return std::vector<Machine>{{"x", "X", {mac1}}}; }
    Outcome perform(const Machine& m, Action) override { return Outcome::unchanged(m.id); }
    Expected<std::string> state(const Machine& m) override { return m.id + "-state"; }
};

} // namespace

TEST(NativePlatformTest, CallsAndTimeouts)
{
    FakeLoop loop;
    InlineWorker worker;
    auto platform = std::make_unique<NativePlatform>("p", true, std::chrono::seconds(5), std::chrono::seconds(9),
                                                     std::make_shared<NativeFake>(), loop, worker);
    EXPECT_EQ(platform->name(), "p");
    EXPECT_TRUE(platform->named());
    EXPECT_TRUE(platform->supports(Machine{}, Action::reset));
    EXPECT_FALSE(platform->supports(Machine{}, Action::update));
    std::optional<Expected<std::vector<Machine>>> loaded;
    platform->load([&](Expected<std::vector<Machine>> r) { loaded = std::move(r); });
    EXPECT_FALSE(loaded);
    loop.run_posted();
    ASSERT_TRUE(loaded && *loaded);
    EXPECT_EQ((**loaded)[0].id, "x");
    EXPECT_TRUE(loop.timers.empty());
    std::optional<Outcome> outcome;
    platform->perform({"m", "M", {}}, mac1, Action::stop, [&](Outcome o) { outcome = o; });
    loop.run_posted();
    EXPECT_EQ(outcome->state, "m");
    std::optional<Expected<std::string>> state;
    platform->state({"m", "M", {}}, [&](Expected<std::string> s) { state = std::move(s); });
    loop.run_posted();
    EXPECT_EQ(**state, "m-state");

    // Timeout: the result arrives too late and is dropped.
    worker.hold = true;
    outcome.reset();
    platform->perform({"m", "M", {}}, mac1, Action::stop, [&](Outcome o) { outcome = o; });
    ASSERT_EQ(loop.timers.size(), 1U);
    EXPECT_EQ(loop.timers.begin()->second.first, std::chrono::seconds(5));
    platform->perform({"m", "M", {}}, mac1, Action::update, [](Outcome) {});
    EXPECT_EQ(loop.timers.rbegin()->second.first, std::chrono::seconds(9));
    loop.cancel_timer(loop.timers.rbegin()->first);
    worker.held.pop_back();
    loop.fire_timers();
    ASSERT_TRUE(outcome);
    EXPECT_EQ(outcome->reason, "timeout");
    EXPECT_EQ(outcome->error->id, "err_platform_timeout");
    worker.held.front()();
    outcome.reset();
    loop.run_posted();
    EXPECT_FALSE(outcome);
    loop.fire_timers();

    // Result after the platform is gone: not posted.
    platform->load([&](Expected<std::vector<Machine>>) { FAIL(); });
    platform.reset();
    worker.held.back()();
    EXPECT_TRUE(loop.posted.empty());
}

TEST(NativePlatformTest, PostAfterPlatformGone)
{
    FakeLoop loop;
    InlineWorker worker;
    auto platform = std::make_unique<NativePlatform>("p", false, std::chrono::seconds(5), std::chrono::seconds(5),
                                                     std::make_shared<NativeFake>(), loop, worker);
    platform->load([&](Expected<std::vector<Machine>>) { FAIL(); });
    platform.reset();
    loop.run_posted();
}

TEST(NativePlatformTest, ThreadWorker)
{
    std::atomic<bool> ran{false};
    thread_worker().start([&ran] { ran = true; });
    for (int i = 0; i < 500 && !ran; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    EXPECT_TRUE(ran);
}

TEST(MachineHelpers, OutcomeAndAllowed)
{
    EXPECT_TRUE(allowed_when(false, Action::start));
    EXPECT_FALSE(allowed_when(true, Action::start));
    EXPECT_TRUE(allowed_when(true, Action::stop));
    EXPECT_FALSE(allowed_when(false, Action::reset));
    const auto u = Outcome::unchanged("off");
    EXPECT_EQ(u.kind, Outcome::Kind::unchanged);
    EXPECT_EQ(u.state, "off");
    const auto f = Outcome::failed(make_error("err_x"), "timeout");
    EXPECT_EQ(f.kind, Outcome::Kind::failed);
    EXPECT_EQ(f.reason, "timeout");
    EXPECT_EQ(Outcome::canceled().kind, Outcome::Kind::canceled);
}

TEST_F(MachineModuleTest, ClaimsAndPerforms)
{
    EXPECT_EQ(module->name(), "mod-a");
    EXPECT_FALSE(module->own_delay());
    start({{"m1", "One", {mac1}}, {"m2", "Two", {mac2}}});
    EXPECT_EQ(host.sink.field("cache_loaded", "macs"), "2");
    EXPECT_EQ(host.changes, 2); // configure and load
    const auto c = module->claims(mac1);
    ASSERT_TRUE(c);
    EXPECT_EQ(c->target, (Target{"a:m1", "One", {mac1}}));
    EXPECT_FALSE(c->raw);
    EXPECT_FALSE(module->claims(mac3));
    EXPECT_TRUE(module->supports(c->target, Action::stop, false));
    EXPECT_FALSE(module->supports(c->target, Action::reset, false));

    std::optional<Outcome> outcome;
    Request r;
    r.action = Action::shutdown;
    module->perform(c->target, mac1, r, [&](Outcome o) { outcome = o; });
    ASSERT_EQ(platform->performed.size(), 1U);
    EXPECT_EQ(platform->performed[0].machine.id, "m1");
    EXPECT_EQ(platform->performed[0].action, Action::shutdown);
    EXPECT_TRUE(outcome);
    std::string state;
    module->state(c->target, [&](Expected<std::string> s) { state = *s; });
    EXPECT_EQ(state, "m1-on");

    // Same signature: the cache stays.
    module->configure(config);
    EXPECT_EQ(built, 1);
    EXPECT_TRUE(module->claims(mac1));
}

TEST_F(MachineModuleTest, ReloadsAndWaits)
{
    start();
    // Unknown MAC: one reload, waiters until it is done.
    std::vector<std::optional<Claim>> answers;
    const auto collect = [&](std::optional<Claim> c) { answers.push_back(std::move(c)); };
    module->ask(mac3, collect);
    module->ask(mac3, collect);
    ASSERT_EQ(platform->loads.size(), 1U);
    platform->finish_load(std::vector<Machine>{{"m3", "Three", {mac3}}});
    ASSERT_EQ(answers.size(), 2U);
    EXPECT_EQ(answers[0]->target.id, "a:m3");
    module->ask(mac2, collect); // within 10 s: from the cache
    EXPECT_TRUE(platform->loads.empty());
    EXPECT_FALSE(answers.back());

    // Cache older than cache_ttl: reloaded on access, the cache answers meanwhile.
    host.fake_clock.unix += 10 * 60;
    EXPECT_TRUE(module->claims(mac3));
    ASSERT_EQ(platform->loads.size(), 1U);
    EXPECT_TRUE(module->claims(mac3)); // load running: not again
    EXPECT_EQ(platform->loads.size(), 1U);
    platform->finish_load(make_error("err_x"));
    EXPECT_EQ(host.sink.last("platform_unavailable")->level, Level::warn);
    EXPECT_FALSE(module->claims(mac3));
}

TEST_F(MachineModuleTest, Conflicts)
{
    start({{"m1", "One", {mac1, mac1}}, {"m2", "Two", {mac1}}});
    EXPECT_EQ(host.sink.count("mac_conflict"), 1U);
    EXPECT_EQ(host.sink.field("mac_conflict", "targets"), "a:m1,a:m2");
    EXPECT_EQ(module->claims(mac1)->target.id, "a:m1");
}

TEST_F(MachineModuleTest, ListsWithTheLoad)
{
    start();
    std::vector<Expected<std::vector<Target>>> lists;
    const auto collect = [&](Expected<std::vector<Target>> l) { lists.push_back(std::move(l)); };
    module->list(collect);
    module->list(collect); // shares the running load
    ASSERT_EQ(platform->loads.size(), 1U);
    platform->finish_load(std::vector<Machine>{{"m2", "Two", {mac2}}});
    ASSERT_EQ(lists.size(), 2U);
    EXPECT_EQ((*lists[1])[0].id, "a:m2");
    module->list(collect);
    platform->finish_load(make_error("err_x"));
    EXPECT_FALSE(lists.back());
}

TEST_F(MachineModuleTest, SwitchedOff)
{
    module->configure(config);
    std::vector<std::optional<Claim>> answers;
    module->ask(mac1, [&](std::optional<Claim> c) { answers.push_back(std::move(c)); });
    std::vector<Expected<std::vector<Target>>> lists;
    module->list([&](Expected<std::vector<Target>> l) { lists.push_back(std::move(l)); });
    config.docker_enabled = false;
    module->configure(config); // waiters get "no" and an empty list
    ASSERT_EQ(answers.size(), 1U);
    EXPECT_FALSE(answers[0]);
    ASSERT_EQ(lists.size(), 1U);
    EXPECT_TRUE(lists[0]->empty());
    platform->finish_load(std::vector<Machine>{{"m1", "One", {mac1}}}); // of the old platform: ignored
    EXPECT_EQ(host.sink.count("cache_loaded"), 0U);
    EXPECT_FALSE(module->claims(mac1));
    EXPECT_FALSE(module->supports(Target{}, Action::start, true));
    module->ask(mac1, [&](std::optional<Claim> c) { answers.push_back(std::move(c)); });
    EXPECT_EQ(answers.size(), 2U);
    module->list([&](Expected<std::vector<Target>> l) { lists.push_back(std::move(l)); });
    EXPECT_EQ(lists.size(), 2U);
}

TEST_F(MachineModuleTest, LateLoadAfterStop)
{
    module->configure(config);
    module->stop();
    platform->finish_load(std::vector<Machine>{});
    EXPECT_EQ(host.sink.count("cache_loaded"), 0U);
}

TEST(NativePlatformTest, Factory)
{
    FakeModuleHost host;
    const auto p = native_platform("p", std::nullopt, 7, std::make_shared<NativeFake>(), host);
    EXPECT_FALSE(p->named());
    EXPECT_TRUE(native_platform("p", true, 7, std::make_shared<NativeFake>(), host)->named());
}
