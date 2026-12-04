// SPDX-License-Identifier: AGPL-3.0-or-later
#include "machines/machines.hpp"
#include "machines/platforms.hpp"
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
const Mac host_mac{0x02, 0, 0, 0, 0, 0x0F};

class FakePlatform : public MachinePlatform {
public:
    explicit FakePlatform(std::string name, bool named = false) : name_(std::move(name)), named_(named) {}
    const std::string& name() const override { return name_; }
    bool named() const override { return named_; }
    bool supports(Action a) const override { return a != unsupported; }
    void load(std::function<void(Expected<std::vector<Machine>>)> done) override { loads.push_back(std::move(done)); }
    void perform(const Machine& m, const Mac& mac, Action a, std::function<void(Outcome)> done) override
    {
        performed.push_back({m.id, mac, a});
        if (sync) {
            done(outcome);
            return;
        }
        pending.push_back(std::move(done));
    }
    void state(const Machine& m, std::function<void(Expected<std::string>)> done) override
    {
        done(m.id == "broken" ? Expected<std::string>(make_error("err_x")) : Expected<std::string>("on"));
    }

    void finish_load(Expected<std::vector<Machine>> r)
    {
        auto done = std::move(loads.front());
        loads.erase(loads.begin());
        done(std::move(r));
    }
    void finish(Outcome o)
    {
        auto done = std::move(pending.front());
        pending.erase(pending.begin());
        done(std::move(o));
    }

    struct Call {
        std::string id;
        Mac mac;
        Action action;
    };
    std::vector<std::function<void(Expected<std::vector<Machine>>)>> loads;
    std::vector<Call> performed;
    std::vector<std::function<void(Outcome)>> pending;
    bool sync = false;
    Outcome outcome;
    Action unsupported = static_cast<Action>(99);

private:
    std::string name_;
    bool named_;
};

class Context : public ReceiverContext {
public:
    Context(Logger& log, EventLoop& loop) : log_(log), loop_(loop) {}
    std::optional<VerifyResult> check(const Datagram&, const Packet&, const std::string& id, Event& e) override
    {
        e.add("target", id);
        checked.push_back(id);
        if (reject) {
            return std::nullopt;
        }
        VerifyResult r;
        r.kind = VerifyResult::Kind::accepted;
        r.action = action;
        r.with_totp = with_totp;
        return r;
    }
    Logger& log() override { return log_; }
    EventLoop& loop() override { return loop_; }
    const std::vector<NetInterface>& interfaces() const override { return nics_; }
    const ServiceConfig& config() const override { return config_; }
    const std::set<Mac>& host_macs() const override { return hosts; }

    std::vector<std::string> checked;
    bool reject = false;
    Action action = Action::start;
    bool with_totp = true;
    std::set<Mac> hosts{host_mac};

private:
    Logger& log_;
    EventLoop& loop_;
    std::vector<NetInterface> nics_;
    ServiceConfig config_;
};

struct Machines : ::testing::Test {
    FakeClock clock;
    FakeLoop loop;
    CaptureSink sink;
    Logger log{sink, Level::debug};
    Context context{log, loop};
    std::shared_ptr<FakePlatform> a = std::make_shared<FakePlatform>("a", true);
    std::shared_ptr<FakePlatform> b = std::make_shared<FakePlatform>("b");
    int factory_calls = 0;
    ServiceConfig config = default_config();
    std::unique_ptr<MachineService> service =
        std::make_unique<MachineService>(loop, log, clock, nullptr, [this](const ServiceConfig&) {
            ++factory_calls;
            return PlatformList{a, b};
        });

    void start(std::vector<Machine> in_a = {{"m1", "One", {mac1}}}, std::vector<Machine> in_b = {})
    {
        service->configure(config, context);
        a->finish_load(std::move(in_a));
        b->finish_load(std::move(in_b));
    }

    void packet(const Mac& mac, std::string_view reason = {})
    {
        Datagram d;
        d.source = ipv4(10, 0, 0, 1);
        d.source_port = 4000;
        PacketParse parse;
        parse.packet = Packet{mac, std::nullopt};
        parse.reason = reason;
        service->handle(d, parse, packet_event("discarded", d), context);
    }

    std::string reason() const { return sink.field("discarded", "reason"); }
};

} // namespace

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

    ServiceConfig c = default_config();
    const auto base = platform_signature(c);
    c.cache_ttl = 99;
    EXPECT_EQ(platform_signature(c), base);
    c.docker_enabled = false;
    EXPECT_NE(platform_signature(c), base);
    c.docker_enabled = true;
    Profile p;
    p.name = "x";
    p.list = "l";
    c.profiles.push_back(p);
    EXPECT_NE(platform_signature(c), base);
}

TEST_F(Machines, LoadAndExecute)
{
    start({{"m1", "One", {mac1}}}, {{"m2", "Two", {mac2}}});
    EXPECT_EQ(sink.count("cache_loaded"), 2U);
    EXPECT_EQ(sink.field("cache_loaded", "macs"), "1");
    EXPECT_TRUE(service->claims(mac1));
    EXPECT_FALSE(service->claims(mac3));

    packet(mac1);
    ASSERT_EQ(a->performed.size(), 1U);
    EXPECT_EQ(a->performed[0].id, "m1");
    EXPECT_EQ(context.checked.back(), "a:m1");
    packet(mac1); // queued behind the first job (MACH-4)
    EXPECT_EQ(a->performed.size(), 1U);
    a->finish(Outcome{});
    EXPECT_EQ(sink.count("executed"), 1U);
    EXPECT_EQ(sink.field("executed", "name"), "One");
    ASSERT_EQ(a->performed.size(), 2U);
    Outcome out;
    out.out = "hello";
    a->finish(out);
    EXPECT_EQ(sink.field("command_output", "out"), "hello");

    packet(mac2);
    b->finish(Outcome::unchanged("running"));
    EXPECT_EQ(sink.field("state_unchanged", "state"), "running");
    packet(mac2);
    auto failed = Outcome::failed(make_error("err_process_timeout", {"p"}), "timeout");
    failed.err = "boom";
    b->finish(failed);
    EXPECT_EQ(sink.field("action_failed", "reason"), "timeout");
    EXPECT_EQ(sink.field("action_failed", "err"), "boom");
    packet(mac2);
    b->finish(Outcome::failed(make_error("err_x")));
    EXPECT_EQ(sink.field("action_failed", "reason"), "");

    a->sync = true;
    packet(mac1);
    packet(mac1);
    EXPECT_EQ(a->performed.size(), 4U);
}

TEST_F(Machines, DiscardsAndUnknown)
{
    start();
    packet(mac1, "bad_code");
    EXPECT_EQ(reason(), "bad_code");
    EXPECT_EQ(sink.field("discarded", "target"), "a:m1");
    context.reject = true;
    packet(mac1);
    EXPECT_TRUE(a->performed.empty());
    context.reject = false;
    a->unsupported = Action::start;
    packet(mac1);
    EXPECT_EQ(reason(), "action_not_supported");
    a->unsupported = static_cast<Action>(99);

    // Unknown MAC: one reload of every platform, the packet waits for it.
    packet(mac3);
    ASSERT_EQ(a->loads.size(), 1U);
    ASSERT_EQ(b->loads.size(), 1U);
    for (std::size_t i = 0; i < max_deferred; ++i) {
        packet(mac3); // within 10 s: no new load, waits (the last one is over the limit)
    }
    EXPECT_EQ(a->loads.size(), 1U);
    EXPECT_EQ(sink.count("discarded"), 3U);
    a->finish_load(std::vector<Machine>{{"m1", "One", {mac1}}});
    b->finish_load(make_error("err_x"));
    EXPECT_EQ(sink.count("discarded"), 3U + max_deferred);
    EXPECT_EQ(reason(), "unknown_target");
    EXPECT_EQ(sink.last("platform_unavailable")->level, Level::info);
    packet(mac3); // no reload within 10 s
    EXPECT_TRUE(a->loads.empty());

    clock.unix += 11;
    packet(mac3);
    a->finish_load(std::vector<Machine>{{"m3", "Three", {mac3}}});
    b->finish_load(std::vector<Machine>{});
    EXPECT_EQ(a->performed.back().id, "m3");
    a->finish(Outcome{});

    // Cache older than cache_ttl: reloaded on access, the current cache serves the packet.
    clock.unix += 10 * 60;
    packet(mac3);
    EXPECT_EQ(a->loads.size(), 1U);
    EXPECT_EQ(a->performed.size(), 2U);
    a->finish_load(make_error("err_x"));
    EXPECT_EQ(sink.last("platform_unavailable")->level, Level::warn);
    EXPECT_FALSE(service->claims(mac3));
}

TEST_F(Machines, Conflicts)
{
    config.host_macs = {host_mac};
    start({{"m1", "One", {mac1, mac1, host_mac}}}, {{"m2", "Two", {mac1}}});
    ASSERT_EQ(sink.count("mac_conflict"), 2U);
    packet(mac1);
    EXPECT_EQ(reason(), "ambiguous_target");
    const auto* host = sink.last("mac_conflict");
    EXPECT_EQ(*host->find("targets"), "a:m1,b:m2");
    bool host_logged = false;
    for (const auto& e : sink.events) {
        if (e.name == "mac_conflict" && *e.find("targets") == "host,a:m1") {
            host_logged = e.level == Level::error;
        }
    }
    EXPECT_TRUE(host_logged);

    sink.events.clear();
    config.host_enabled = false;
    service->configure(config, context);
    EXPECT_EQ(factory_calls, 1);
    packet(mac3); // reload of the current platforms
    config.docker_enabled = false;
    service->configure(config, context);
    EXPECT_EQ(factory_calls, 2);
    a->finish_load(std::vector<Machine>{}); // load of the replaced platforms: ignored
    EXPECT_EQ(sink.count("cache_loaded"), 0U);
    a->finish_load(std::vector<Machine>{{"m1", "One", {host_mac}}});
    EXPECT_EQ(sink.count("mac_conflict"), 0U);
    EXPECT_EQ(sink.count("cache_loaded"), 1U);
    b->loads.clear();
}

TEST_F(Machines, RelayForOtherMacs)
{
    struct FakeRelay : ReceiverExtension {
        void configure(const ServiceConfig&, ReceiverContext&) override { ++configured; }
        void handle(const Datagram&, const PacketParse& parse, Event, ReceiverContext&) override
        {
            handled.push_back(parse.packet->mac);
        }
        bool claims(const Mac&) const override { return false; }
        void stop() override { stopped = true; }
        int configured = 0;
        std::vector<Mac> handled;
        bool stopped = false;
    };
    auto owned = std::make_unique<FakeRelay>();
    auto* relay = owned.get();
    service = std::make_unique<MachineService>(
        loop, log, clock, nullptr, [this](const ServiceConfig&) { return PlatformList{a, b}; }, std::move(owned));
    MacSettings forwarded;
    forwarded.mac = mac1;
    forwarded.forward = std::vector<ForwardEntry>{};
    config.macs.push_back(forwarded);
    start();
    EXPECT_EQ(relay->configured, 1);
    // A machine wins over a forward entry of its MAC (MACH-2).
    EXPECT_EQ(sink.field("mac_conflict", "targets"), "a:m1,forward");
    EXPECT_EQ(sink.last("mac_conflict")->level, Level::warn);
    packet(mac1);
    EXPECT_EQ(a->performed.size(), 1U);
    EXPECT_TRUE(relay->handled.empty());

    // Not a machine after the reload: the relay decides.
    packet(mac3);
    EXPECT_TRUE(relay->handled.empty());
    a->finish_load(std::vector<Machine>{{"m1", "One", {mac1}}});
    b->finish_load(std::vector<Machine>{});
    EXPECT_EQ(relay->handled, std::vector<Mac>{mac3});
    packet(mac2); // no reload within 10 s
    EXPECT_EQ(relay->handled, (std::vector<Mac>{mac3, mac2}));
    EXPECT_EQ(sink.count("discarded"), 0U);

    service->configure(config, context);
    EXPECT_EQ(relay->configured, 2);
    service->stop();
    EXPECT_TRUE(relay->stopped);
}

TEST_F(Machines, PendingActions)
{
    config.machine_shutdown_delay = 30;
    config.machine_restart_delay = 0;
    MacSettings own;
    own.mac = mac2;
    own.shutdown_delay = 0;
    config.macs.push_back(own);
    start({{"m1", "One", {mac1}}, {"m2", "Two", {mac2}}});

    context.action = Action::shutdown;
    packet(mac1);
    EXPECT_EQ(service->pending_count(), 1U);
    EXPECT_EQ(sink.field("pending_scheduled", "delay"), "30");
    packet(mac1); // replaces the pending action
    EXPECT_EQ(service->pending_count(), 1U);
    EXPECT_EQ(loop.timers.size(), 1U);
    loop.fire_timers();
    EXPECT_EQ(service->pending_count(), 0U);
    ASSERT_EQ(a->performed.size(), 1U);
    EXPECT_EQ(a->performed[0].action, Action::shutdown);
    a->finish(Outcome{});

    packet(mac2); // [mac] shutdown_delay = 0
    EXPECT_EQ(a->performed.size(), 2U);
    a->finish(Outcome{});
    context.action = Action::restart;
    packet(mac1); // restart_delay = 0
    EXPECT_EQ(a->performed.size(), 3U);
    a->finish(Outcome{});

    context.action = Action::shutdown;
    packet(mac1);
    context.action = Action::start;
    context.with_totp = false;
    packet(mac1);
    EXPECT_EQ(sink.field("state_unchanged", "state"), "pending");
    context.with_totp = true;
    packet(mac1);
    EXPECT_EQ(sink.field("pending_canceled", "canceled"), "shutdown");
    EXPECT_EQ(service->pending_count(), 0U);
    EXPECT_EQ(a->performed.back().action, Action::start);
    a->finish(Outcome{});

    context.action = Action::shutdown;
    packet(mac1);
    context.action = Action::stop;
    packet(mac1);
    EXPECT_EQ(sink.count("pending_canceled"), 2U);
    EXPECT_EQ(a->performed.back().action, Action::stop);

    context.action = Action::shutdown;
    packet(mac1);
    service->stop();
    EXPECT_EQ(sink.count("pending_dropped"), 1U);
    a->finish(Outcome{}); // after stop: ignored
    EXPECT_EQ(sink.count("executed"), 4U);
}

TEST_F(Machines, DestructorCancelsTimers)
{
    config.machine_shutdown_delay = 30;
    start();
    context.action = Action::shutdown;
    packet(mac1);
    EXPECT_EQ(loop.timers.size(), 1U);
    service.reset();
    EXPECT_TRUE(loop.timers.empty());
    a->loads.clear();
}

namespace {

class FakeBackend : public NativeBackend {
public:
    Expected<std::vector<Machine>> list() override { return std::vector<Machine>{{"x", "X", {mac1}}}; }
    Outcome perform(const Machine& m, Action) override { return Outcome::unchanged(m.id); }
    Expected<std::string> state(const Machine& m) override { return m.id + "-state"; }
};

class InlineWorker : public Worker {
public:
    void start(std::function<void()> job) override
    {
        if (hold) {
            held.push_back(std::move(job));
        } else {
            job();
        }
    }
    bool hold = false;
    std::vector<std::function<void()>> held;
};

} // namespace

TEST(NativePlatformTest, CallsAndTimeouts)
{
    FakeLoop loop;
    InlineWorker worker;
    auto platform = std::make_unique<NativePlatform>("p", true, std::chrono::seconds(5),
                                                     std::make_shared<FakeBackend>(), loop, worker);
    EXPECT_EQ(platform->name(), "p");
    EXPECT_TRUE(platform->named());
    EXPECT_TRUE(platform->supports(Action::reset));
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
    auto platform = std::make_unique<NativePlatform>("p", false, std::chrono::seconds(5),
                                                     std::make_shared<FakeBackend>(), loop, worker);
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

namespace {

class PostingPlatform : public FakePlatform {
public:
    PostingPlatform(std::string name, EventLoop& loop, Expected<std::vector<Machine>> machines)
        : FakePlatform(std::move(name)), loop_(loop), machines_(std::move(machines))
    {
    }
    void load(std::function<void(Expected<std::vector<Machine>>)> done) override
    {
        loop_.post([this, done] { done(machines_); });
    }
    void state(const Machine& m, std::function<void(Expected<std::string>)> done) override
    {
        loop_.post([this, m, done] { FakePlatform::state(m, done); });
    }

private:
    EventLoop& loop_;
    Expected<std::vector<Machine>> machines_;
};

} // namespace

TEST(MachineListTest, LoadsAll)
{
    FakeLoop loop;
    EXPECT_TRUE(list_machines({}, loop, nullptr).empty());
    PlatformList platforms{
        std::make_shared<PostingPlatform>("a", loop, std::vector<Machine>{{"m", "M", {mac1}}, {"broken", "B", {}}}),
        std::make_shared<PostingPlatform>("b", loop, make_error("err_x", {}))};
    const auto list = list_machines(platforms, loop, nullptr);
    ASSERT_EQ(list.size(), 2U);
    EXPECT_EQ(list[0].platform, "a");
    ASSERT_EQ(list[0].machines.size(), 2U);
    EXPECT_EQ(list[0].machines[0].second, "on");
    EXPECT_EQ(list[0].machines[1].second, "err_x");
    EXPECT_TRUE(list[1].error);
    EXPECT_TRUE(loop.stopped);
}

TEST(PlatformFactoryTest, Order)
{
    FakeLoop loop;
    CaptureSink sink;
    Logger log(sink);
    class NoRunner : public ProcessRunner {
    public:
        void run(const std::vector<std::string>&, std::chrono::seconds, std::function<void(ProcessResult)>) override {}
        void run_as(const std::string&, const std::vector<std::string>&, std::chrono::seconds,
                    std::function<void(ProcessResult)>) override
        {
        }
    } runner;
    InlineWorker worker;
    const PlatformDeps deps{loop, runner, log, worker};
    ServiceConfig c = default_config();
    Profile p;
    p.name = "vbox";
    p.list = "l";
    c.profiles.push_back(p);
    const NativeFactory native = [](const ServiceConfig&, const PlatformDeps& d) {
        return PlatformList{native_platform("hyperv", true, 5, std::make_shared<FakeBackend>(), d)};
    };
    const auto names = [](const PlatformList& list) {
        std::vector<std::string> out;
        for (const auto& platform : list) {
            out.push_back(platform->name() + (platform->named() ? "+" : ""));
        }
        return out;
    };
    EXPECT_EQ(names(machine_platforms(c, deps, native)),
              (std::vector<std::string>{"hyperv+", "docker", "compose", "vbox+"}));
    c.docker_enabled = true;
    EXPECT_EQ(names(machine_platforms(c, deps, native))[1], "docker+");
    c.docker_enabled = false;
    EXPECT_EQ(names(machine_platforms(c, deps, native)), (std::vector<std::string>{"hyperv+", "vbox+"}));
}
