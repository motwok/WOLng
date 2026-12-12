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

#include "modules/command/command_platform.hpp"
#include "unit/fakes.hpp"

#include <gtest/gtest.h>

using namespace wolng;
using namespace wolng::test;

namespace {

const Mac mac1{0x02, 0, 0, 0, 0, 0x01};

class ScriptRunner : public ProcessRunner {
public:
    void run(const std::vector<std::string>& argv, std::chrono::seconds timeout,
             std::function<void(ProcessResult)> done) override
    {
        calls.push_back({"", argv, timeout});
        done(next());
    }
    void run_env(const std::vector<std::string>& argv, const std::vector<std::string>&, std::chrono::seconds timeout,
                 std::function<void(ProcessResult)> done) override
    {
        run(argv, timeout, std::move(done));
    }
    void run_as(const std::string& user, const std::vector<std::string>& argv, std::chrono::seconds timeout,
                std::function<void(ProcessResult)> done) override
    {
        calls.push_back({user, argv, timeout});
        done(next());
    }
    ProcessResult next()
    {
        auto r = results.front();
        results.erase(results.begin());
        return r;
    }

    struct Call {
        std::string user;
        std::vector<std::string> argv;
        std::chrono::seconds timeout;
    };
    std::vector<Call> calls;
    std::vector<ProcessResult> results;
};

ProcessResult output(std::string out, int code = 0)
{
    ProcessResult r;
    r.exit_code = code;
    r.out = std::move(out);
    return r;
}

struct Cmd : ::testing::Test {
    ScriptRunner runner;
    CaptureSink sink;
    Logger log{sink, Level::debug};
    Profile profile = [] {
        Profile p;
        p.name = "vbox";
        p.list = "list-vms";
        p.status = "state \"{name}\"";
        p.start = "go {id} {mac} {name}";
        p.stop = "kill {id}";
        p.timeout = 7;
        return p;
    }();
    Machine vm{"id1", "VM one", {mac1}};
};

} // namespace

TEST_F(Cmd, Load)
{
    CommandPlatform p(profile, runner, log);
    EXPECT_EQ(p.name(), "vbox");
    EXPECT_TRUE(p.named());
    EXPECT_TRUE(p.supports(Machine{}, Action::start));
    EXPECT_FALSE(p.supports(Machine{}, Action::reset));
    runner.results = {output("02:00:00:00:00:01\tid1\tVM one\njunk\n")};
    std::optional<Expected<std::vector<Machine>>> r;
    p.load([&](Expected<std::vector<Machine>> m) { r = std::move(m); });
    ASSERT_TRUE(*r);
    EXPECT_EQ((**r)[0], vm);
    EXPECT_EQ(runner.calls[0].argv, (std::vector<std::string>{"list-vms"}));
    EXPECT_EQ(runner.calls[0].timeout, std::chrono::seconds(7));
    EXPECT_EQ(sink.field("cache_bad_line", "line"), "junk");

    ProcessResult failed;
    failed.start_error = make_error("err_process_start", {"list-vms", "x"});
    ProcessResult timed_out;
    timed_out.timed_out = true;
    ProcessResult exit = output("", 3);
    exit.err = "bad\nmore";
    runner.results = {failed, timed_out, exit};
    std::vector<std::string> errors;
    for (int i = 0; i < 3; ++i) {
        p.load([&](Expected<std::vector<Machine>> m) { errors.push_back(m.error().id); });
    }
    EXPECT_EQ(errors, (std::vector<std::string>{"err_process_start", "err_process_timeout", "err_process_exit"}));
}

TEST_F(Cmd, PerformWithStatus)
{
    CommandPlatform p(profile, runner, log);
    std::vector<Outcome> outcomes;
    const auto collect = [&](Outcome o) { outcomes.push_back(std::move(o)); };

    runner.results = {output("poweroff\n"), output("started")};
    p.perform(vm, mac1, Action::start, collect);
    EXPECT_EQ(outcomes.back().kind, Outcome::Kind::executed);
    EXPECT_EQ(outcomes.back().out, "started");
    EXPECT_EQ(runner.calls[0].argv, (std::vector<std::string>{"state", "VM one"}));
    EXPECT_EQ(runner.calls[1].argv, (std::vector<std::string>{"go", "id1", "02:00:00:00:00:01", "VM one"}));

    runner.results = {output("running")};
    p.perform(vm, mac1, Action::start, collect);
    EXPECT_EQ(outcomes.back().kind, Outcome::Kind::unchanged);
    EXPECT_EQ(outcomes.back().state, "running");

    ProcessResult slow;
    slow.timed_out = true;
    slow.out = "partial";
    runner.results = {slow};
    p.perform(vm, mac1, Action::stop, collect);
    EXPECT_EQ(outcomes.back().reason, "timeout");
    EXPECT_EQ(outcomes.back().out, "partial");

    auto failing = output("", 2);
    failing.err = "nope";
    runner.results = {output("running"), failing};
    p.perform(vm, mac1, Action::stop, collect);
    EXPECT_EQ(outcomes.back().kind, Outcome::Kind::failed);
    EXPECT_EQ(outcomes.back().error->args, (std::vector<std::string>{"kill", "2", "nope"}));
    EXPECT_EQ(outcomes.back().reason, "");
    EXPECT_EQ(outcomes.back().err, "nope");
}

TEST_F(Cmd, WithoutStatusAndRunAs)
{
    profile.status.clear();
    profile.run_as = "alice";
    CommandPlatform p(profile, runner, log);
    std::optional<Outcome> outcome;
    runner.results = {output("")};
    p.perform(vm, mac1, Action::stop, [&](Outcome o) { outcome = o; });
    EXPECT_EQ(outcome->kind, Outcome::Kind::executed);
    EXPECT_EQ(runner.calls[0].user, "alice");
    std::optional<Expected<std::string>> state;
    p.state(vm, [&](Expected<std::string> s) { state = std::move(s); });
    EXPECT_EQ(**state, "-");
}

TEST_F(Cmd, State)
{
    CommandPlatform p(profile, runner, log);
    std::vector<Expected<std::string>> states;
    runner.results = {output("running\n"), output("", 1)};
    p.state(vm, [&](Expected<std::string> s) { states.push_back(std::move(s)); });
    p.state(vm, [&](Expected<std::string> s) { states.push_back(std::move(s)); });
    EXPECT_EQ(*states[0], "running");
    EXPECT_EQ(states[1].error().id, "err_process_exit");
}

TEST(CommandModule, Factory)
{
    FakeModuleHost host;
    Profile p;
    p.name = "vbox";
    p.list = "list";
    auto module = make_command_module(host, p);
    EXPECT_EQ(module->name(), "vbox");
    module->configure(default_config());
    ASSERT_EQ(host.process_runner.calls.size(), 1U);
    EXPECT_EQ(host.process_runner.calls[0], std::vector<std::string>{"list"});
    EXPECT_EQ(host.sink.count("platform_unavailable"), 1U);
}
