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

// End-to-end tests with the built programs over loopback (TST-2). Host actions are only logged
// (WOLNG_TEST_HOOKS); the store lives in a test directory or HKCU test key (WOLNG_TEST_ROOT).

#include "core/mac.hpp"
#include "core/text.hpp"
#include "platform/platform.hpp"

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#else
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

using namespace wolng;

namespace {

#if defined(_WIN32)
const std::string exe = ".exe";
#else
const std::string exe;
#endif

void set_env(const std::string& name, const std::string& value)
{
#if defined(_WIN32)
    _putenv_s(name.c_str(), value.c_str());
#else
    setenv(name.c_str(), value.c_str(), 1);
#endif
}

void unset_env(const std::string& name)
{
#if defined(_WIN32)
    _putenv_s(name.c_str(), "");
#else
    unsetenv(name.c_str());
#endif
}

int process_id()
{
#if defined(_WIN32)
    return _getpid();
#else
    return getpid();
#endif
}

std::string bin(const std::string& name)
{
    return (std::filesystem::path(WOLNG_BIN_DIR) / (name + exe)).string();
}

struct Running {
    std::optional<ProcessResult> result;
};

class Programs : public ::testing::Test {
protected:
    void SetUp() override
    {
        dir_ = std::filesystem::temp_directory_path() / ("wolng-it-" + std::to_string(process_id()));
        std::filesystem::remove_all(dir_);
        std::filesystem::create_directories(dir_);
#if defined(_WIN32)
        root_ = "WOLngIT" + std::to_string(process_id());
        set_env("APPDATA", (dir_ / "appdata").string());
#else
        std::filesystem::permissions(dir_, std::filesystem::perms::owner_all);
        root_ = (dir_ / "store").string();
        std::filesystem::create_directories(root_);
        std::filesystem::permissions(root_, std::filesystem::perms::owner_all);
        set_env("HOME", (dir_ / "home").string());
        unset_env("XDG_CONFIG_HOME");
#endif
        // The module binaries in a folder that passes LOAD-2.
        const auto modules = dir_ / "modules";
        std::filesystem::create_directories(modules);
        for (const auto& file : std::filesystem::directory_iterator(WOLNG_MODULE_DIR)) {
            std::filesystem::copy_file(file.path(), modules / file.path().filename());
#if !defined(_WIN32)
            std::filesystem::permissions(modules / file.path().filename(), std::filesystem::perms(0755));
#endif
        }
#if !defined(_WIN32)
        std::filesystem::permissions(modules, std::filesystem::perms(0755));
#endif
        set_env("WOLNG_TEST_MODULE_DIR", modules.string());
        set_env("WOLNG_TEST_ROOT", root_);
        // No startup window (CHK-8.3) unless a test sets one.
        set_env("WOLNG_TEST_STARTUP_WINDOW_S", "0");
        unset_env("WOLNG_TEST_EXIT_AFTER_MS");
    }

    void TearDown() override
    {
#if defined(_WIN32)
        run({"reg", "delete", "HKCU\\Software\\" + root_, "/f"});
        run({"reg", "delete", "HKCU\\Software\\" + root_ + "B", "/f"});
#endif
        unset_env("WOLNG_TEST_STARTUP_WINDOW_S");
        unset_env("WOLNG_TEST_ROOT");
        std::error_code ec;
        std::filesystem::remove_all(dir_, ec);
    }

    std::shared_ptr<Running> start(std::vector<std::string> argv)
    {
        auto r = std::make_shared<Running>();
        runner_->run(argv, std::chrono::seconds(60), [this, r](ProcessResult result) {
            r->result = std::move(result);
            loop_->stop();
        });
        return r;
    }

    ProcessResult wait(const std::shared_ptr<Running>& r)
    {
        while (!r->result) {
            loop_->run();
        }
        return *r->result;
    }

    ProcessResult run(std::vector<std::string> argv) { return wait(start(std::move(argv))); }

    void pause(int ms)
    {
        bool done = false;
        loop_->add_timer(std::chrono::milliseconds(ms), [&] {
            done = true;
            loop_->stop();
        });
        while (!done) {
            loop_->run();
        }
    }

    // The same action to the same MAC again needs a new code (CHK-8): waits for the next time step.
    void next_time_step()
    {
        const auto now =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
                .count();
        pause(static_cast<int>(30000 - now % 30000) + 200);
    }

    // Test builds stop on this datagram (daemon.cpp).
    static void send_text(std::uint16_t port, const std::string& text)
    {
        (void)make_udp_sender()->send(ipv4(127, 0, 0, 1), port,
                                      {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}, {});
    }

    static void stop_service(std::uint16_t port) { send_text(port, "WOLNG_TEST_STOP"); }

    std::string key_of(const std::string& program, const std::string& id)
    {
        auto r = run({bin(program), "key", "show", id});
        return std::string(trim(r.out));
    }

    std::unique_ptr<EventLoop> loop_ = make_event_loop();
    std::unique_ptr<ProcessRunner> runner_ = make_process_runner(*loop_);
    std::filesystem::path dir_;
    std::string root_;
};

bool contains(const std::string& text, const std::string& part)
{
    return text.find(part) != std::string::npos;
}

} // namespace

TEST_F(Programs, VersionAndHelp)
{
    for (const auto* p : {"wolng", "wolngd"}) {
        const auto v = run({bin(p), "version"});
        EXPECT_EQ(v.exit_code, 0) << p;
        EXPECT_TRUE(contains(v.out, std::string(p) + " ")) << v.out;
        EXPECT_EQ(run({bin(p), "help"}).exit_code, 0);
        EXPECT_EQ(run({bin(p), "--bogus"}).exit_code, 2);
    }
    const auto modules = run({bin("wolngd"), "module", "list"});
    EXPECT_EQ(modules.exit_code, 0) << modules.err;
    EXPECT_TRUE(contains(modules.out, "host\t")) << modules.out;
    EXPECT_TRUE(contains(modules.out, "relay\t")) << modules.out;
    EXPECT_TRUE(contains(modules.out, "docker-container\t")) << modules.out;
    EXPECT_FALSE(contains(modules.out, "skipped")) << modules.out;
}

TEST_F(Programs, SenderToHostService)
{
    ASSERT_EQ(run({bin("wolngd"), "key", "generate", "5", "-comment", "it"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolngd"), "target", "grant", "host", "5"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolngd"), "config", "set", "general", "listen", "47100"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolngd"), "config", "set", "host", "mac", "02:00:00:00:00:31"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolngd"), "config", "set", "general", "log_level", "debug"}).exit_code, 0);
    EXPECT_EQ(run({bin("wolngd"), "config", "check"}).exit_code, 0);
    const auto key = key_of("wolngd", "5");
    ASSERT_EQ(key.size(), 32U);
    ASSERT_EQ(run({bin("wolng"), "key", "set", "5", key}).exit_code, 0);
    ASSERT_EQ(
        run({bin("wolng"), "target", "add", "self", "02:00:00:00:00:31", "127.0.0.1:47100", "-keyid", "5"}).exit_code,
        0);

    set_env("WOLNG_TEST_EXIT_AFTER_MS", "60000");
    auto service = start({bin("wolngd"), "run"});
    unset_env("WOLNG_TEST_EXIT_AFTER_MS");
    pause(2000);
    EXPECT_EQ(run({bin("wolng"), "self", "-action", "shutdown"}).exit_code, 0);
    EXPECT_EQ(run({bin("wolng"), "02:00:00:00:00:31", "[::1]:47100", "-keyid", "5"}).exit_code, 0);
    EXPECT_EQ(run({bin("wolng"), "self", "-action", "stop"}).exit_code, 0);
    EXPECT_EQ(run({bin("wolng"), "self", "-action", "shutdown-now"}).exit_code, 0);
    EXPECT_EQ(run({bin("wolng"), "02:00:00:00:00:31", "127.0.0.1", "-port", "47100"}).exit_code, 0);
    EXPECT_EQ(run({bin("wolngd"), "config", "set", "host", "restart_delay", "0"}).exit_code, 0);
    pause(3000);
    EXPECT_EQ(run({bin("wolng"), "self", "-action", "restart"}).exit_code, 0);
    send_text(47100, "WOLNG_TEST_RELOAD");
    pause(500);
    stop_service(47100);
    const auto r = wait(service);
    EXPECT_EQ(r.exit_code, 0) << r.err;
    const auto& log = r.err;
    EXPECT_TRUE(contains(log, " info started ")) << log;
    EXPECT_TRUE(contains(log, "module_loaded name=relay")) << log;
    EXPECT_TRUE(contains(log, "hook=host_shutdown delay=60")) << log;
    EXPECT_TRUE(contains(log, "pending_scheduled")) << log;
    EXPECT_TRUE(contains(log, "pending_canceled")) << log;
    EXPECT_TRUE(contains(log, "reason=action_not_supported")) << log;
    EXPECT_TRUE(contains(log, "reason=totp_required")) << log;
    EXPECT_TRUE(contains(log, "config_reloaded sections=host")) << log;
    EXPECT_TRUE(contains(log, "hook=host_restart delay=0")) << log;
    EXPECT_TRUE(contains(log, "config_reloaded sections=-")) << log;
    EXPECT_TRUE(contains(log, " info stopped")) << log;
}

TEST_F(Programs, KeyFromStandardInputAndAdminCheck)
{
    // Standard input of the child is empty: no valid key.
    EXPECT_EQ(run({bin("wolngd"), "key", "set", "9", "-"}).exit_code, 1);
    EXPECT_EQ(run({bin("wolng"), "key", "set", "9", "-"}).exit_code, 1);
    // Without the test root the real administrator check applies; the result depends on the account.
    unset_env("WOLNG_TEST_ROOT");
    EXPECT_EQ(run({bin("wolngd"), "version"}).exit_code, 0);
    const auto listed = run({bin("wolngd"), "target", "list"});
    // English or German message, depending on the UI language.
    EXPECT_TRUE(listed.exit_code == 0 || contains(listed.err, "dministrator")) << listed.err;
    set_env("WOLNG_TEST_ROOT", root_);
}

TEST_F(Programs, RelayChainToHostService)
{
    ASSERT_EQ(run({bin("wolngd"), "key", "generate", "7"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolngd"), "target", "grant", "host", "7"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolngd"), "config", "set", "general", "listen", "47110"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolngd"), "config", "set", "host", "mac", "02:00:00:00:00:41"}).exit_code, 0);
    const auto key = key_of("wolngd", "7");

    // A second wolngd as the relay, with a store of its own.
    const auto relay_root = root_ + "B";
#if !defined(_WIN32)
    std::filesystem::create_directories(relay_root);
    std::filesystem::permissions(relay_root, std::filesystem::perms::owner_all);
#endif
    const auto relay_cmd = [&](std::vector<std::string> args) {
        args.insert(args.begin(), bin("wolngd"));
        set_env("WOLNG_TEST_ROOT", relay_root);
        auto r = start(std::move(args));
        set_env("WOLNG_TEST_ROOT", root_);
        return r;
    };
    const auto relay_run = [&](std::vector<std::string> args) { return wait(relay_cmd(std::move(args))); };
    ASSERT_EQ(relay_run({"key", "set", "7", key}).exit_code, 0);
    ASSERT_EQ(relay_run({"target", "grant", "02:00:00:00:00:41", "7"}).exit_code, 0);
    ASSERT_EQ(relay_run({"config", "set", "general", "listen", "47111"}).exit_code, 0);
    ASSERT_EQ(relay_run({"config", "set", "host", "mac", "02:00:00:00:00:42"}).exit_code, 0);
    ASSERT_EQ(relay_run({"config", "set", "relay", "forward", "127.0.0.1:47110,127.0.0.1:47111"}).exit_code, 0);
    ASSERT_EQ(relay_run({"config", "set", "relay", "protect_mode", "include"}).exit_code, 0);
    ASSERT_EQ(relay_run({"config", "set", "relay", "protect", "02:00:00:00:00:41"}).exit_code, 0);
    ASSERT_EQ(relay_run({"config", "set", "relay", "strip_password", "yes"}).exit_code, 0);
    ASSERT_EQ(relay_run({"target", "start-without-totp", "host", "no"}).exit_code, 0);
    EXPECT_EQ(relay_run({"config", "show"}).exit_code, 0);
    EXPECT_EQ(relay_run({"target", "list"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolng"), "key", "set", "7", key}).exit_code, 0);

    set_env("WOLNG_TEST_EXIT_AFTER_MS", "60000");
    auto host = start({bin("wolngd"), "run", "-log-level", "debug"});
    auto relay = relay_cmd({"run", "-log-level", "debug"});
    unset_env("WOLNG_TEST_EXIT_AFTER_MS");
    pause(2000);
    EXPECT_EQ(
        run({bin("wolng"), "02:00:00:00:00:41", "127.0.0.1:47111", "-keyid", "7", "-action", "shutdown"}).exit_code, 0);
    EXPECT_EQ(run({bin("wolng"), "02:00:00:00:00:41", "127.0.0.1:47111", "-keyid", "7"}).exit_code, 0);
    EXPECT_EQ(run({bin("wolng"), "02:00:00:00:00:41", "127.0.0.1:47111"}).exit_code, 0);
    EXPECT_EQ(run({bin("wolng"), "02:00:00:00:00:99", "127.0.0.1:47111"}).exit_code, 0);
    pause(500);
    stop_service(47110);
    stop_service(47111);
    const auto h = wait(host);
    const auto r = wait(relay);
    EXPECT_TRUE(contains(r.err, "forwarded")) << r.err;
    EXPECT_TRUE(contains(r.err, "verified=yes")) << r.err;
    EXPECT_TRUE(contains(r.err, "size=102")) << r.err;
    EXPECT_TRUE(contains(r.err, "reason=loop")) << r.err;
    EXPECT_TRUE(contains(r.err, "reason=totp_required")) << r.err;
    EXPECT_TRUE(contains(h.err, "pending_scheduled")) << h.err;
    // The stripped start packet has no password; the host requires one.
    EXPECT_TRUE(contains(h.err, "reason=totp_required")) << h.err;
}

// Groups of the module multiplex (spec 13f): the host, a nested group with a relayed MAC, an unknown member.
TEST_F(Programs, MultiplexGroups)
{
    const auto d = [&](std::vector<std::string> args) {
        args.insert(args.begin(), bin("wolngd"));
        return run(args);
    };
    ASSERT_EQ(d({"config", "set", "general", "listen", "47140"}).exit_code, 0);
    ASSERT_EQ(d({"config", "set", "host", "mac", "02:00:00:00:00:71"}).exit_code, 0);
    ASSERT_EQ(d({"config", "set", "relay", "forward", "127.0.0.1:47141"}).exit_code, 0);
    ASSERT_EQ(d({"config", "set", "multiplex all", "mac", "02:00:00:00:00:70"}).exit_code, 0);
    ASSERT_EQ(d({"config", "set", "multiplex all", "targets", "host,inner,nothing"}).exit_code, 0);
    ASSERT_EQ(d({"config", "set", "multiplex inner", "targets", "02:00:00:00:00:79"}).exit_code, 0);
    ASSERT_EQ(d({"config", "set", "multiplex inner", "mac", "02:00:00:00:00:72"}).exit_code, 0);
    const auto check = d({"config", "check"});
    EXPECT_EQ(check.exit_code, 0) << check.out << check.err;
    // config set checks the value alone; the cycle shows in config check.
    EXPECT_EQ(d({"config", "set", "multiplex inner", "targets", "all"}).exit_code, 0);
    EXPECT_EQ(d({"config", "check"}).exit_code, 1);
    ASSERT_EQ(d({"config", "set", "multiplex inner", "targets", "02:00:00:00:00:79"}).exit_code, 0);
    const auto scan = d({"target", "scan"});
    EXPECT_TRUE(contains(scan.out, "multiplex\tok")) << scan.out;
    EXPECT_TRUE(contains(scan.out, "multiplex:all\tall\t02:00:00:00:00:70\t-")) << scan.out;
    ASSERT_EQ(d({"key", "generate", "5"}).exit_code, 0);
    ASSERT_EQ(d({"target", "grant", "all", "5"}).exit_code, 0);
    ASSERT_EQ(d({"target", "grant", "multiplex:inner", "5"}).exit_code, 0);
    ASSERT_EQ(d({"target", "grant", "host", "5"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolng"), "key", "set", "5", key_of("wolngd", "5")}).exit_code, 0);

    set_env("WOLNG_TEST_EXIT_AFTER_MS", "60000");
    auto service = start({bin("wolngd"), "run", "-log-level", "debug"});
    unset_env("WOLNG_TEST_EXIT_AFTER_MS");
    pause(2000);
    // Both packets in one time step: the second is a replay.
    const auto now =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count();
    if (now % 30000 > 25000) {
        next_time_step();
    }
    const std::vector<std::string> send = {bin("wolng"), "02:00:00:00:00:70", "127.0.0.1:47140",
                                           "-keyid",     "5",                 "-action",
                                           "shutdown"};
    EXPECT_EQ(run(send).exit_code, 0);
    pause(500);
    EXPECT_EQ(run(send).exit_code, 0);
    pause(500);
    stop_service(47140);
    const auto r = wait(service);
    const auto& log = r.err;
    EXPECT_TRUE(contains(log, "module_loaded name=multiplex")) << log;
    EXPECT_TRUE(contains(log, "target=multiplex:all keyid=5 action=shutdown name=all members=3")) << log;
    EXPECT_TRUE(contains(log, "via=multiplex:all mac=02:00:00:00:00:72 target=multiplex:inner")) << log;
    EXPECT_TRUE(contains(log, "pending_scheduled src=127.0.0.1:")) << log;
    EXPECT_TRUE(contains(log, "via=multiplex:all mac=02:00:00:00:00:71 target=host")) << log;
    EXPECT_TRUE(contains(log, "hook=host_shutdown")) << log;
    EXPECT_TRUE(contains(log, "forwarded")) << log;
    EXPECT_TRUE(contains(log, "via=multiplex:inner mac=02:00:00:00:00:79")) << log;
    EXPECT_TRUE(contains(log, "via=multiplex:all target=nothing reason=member_unknown")) << log;
    EXPECT_TRUE(contains(log, "target=multiplex:all keyid=5 reason=replayed")) << log;
}

TEST_F(Programs, StartFailures)
{
    ASSERT_EQ(run({bin("wolngd"), "config", "set", "general", "listen", "47120"}).exit_code, 0);
    set_env("WOLNG_TEST_EXIT_AFTER_MS", "60000");
    auto a = start({bin("wolngd"), "run"});
    pause(2000);
    // Second instance on the same port: no socket (NET-4), exit 1.
    const auto b = run({bin("wolngd"), "run"});
    unset_env("WOLNG_TEST_EXIT_AFTER_MS");
    EXPECT_EQ(b.exit_code, 1);
    EXPECT_TRUE(contains(b.err, "listen_failed")) << b.err;
    stop_service(47120);
    EXPECT_EQ(wait(a).exit_code, 0);
#if !defined(_WIN32)
    std::ofstream(root_ + "/wolngd.conf") << "[general]\nlisten = nonsense\n";
    std::filesystem::permissions(root_ + "/wolngd.conf",
                                 std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);
    const auto c = run({bin("wolngd"), "run"});
    EXPECT_EQ(c.exit_code, 1);
    EXPECT_TRUE(contains(c.err, "config_invalid")) << c.err;
    EXPECT_EQ(run({bin("wolngd"), "config", "check"}).exit_code, 1);
#endif
}

TEST_F(Programs, ServiceMode)
{
#if defined(_WIN32)
    const auto r = run({bin("wolngd"), "service"});
    EXPECT_EQ(r.exit_code, 1);
    EXPECT_TRUE(contains(r.err, "1063")) << r.err;
#else
    ASSERT_EQ(run({bin("wolngd"), "config", "set", "general", "listen", "47130"}).exit_code, 0);
    const auto path = (dir_ / "notify").string();
    const int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::snprintf(addr.sun_path, sizeof addr.sun_path, "%s", path.c_str());
    ASSERT_EQ(bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr), 0);
    set_env("NOTIFY_SOCKET", path);
    // The safety timer ends this one: the readiness message is what is tested.
    set_env("WOLNG_TEST_EXIT_AFTER_MS", "1500");
    const auto r = run({bin("wolngd"), "service"});
    unset_env("NOTIFY_SOCKET");
    unset_env("WOLNG_TEST_EXIT_AFTER_MS");
    EXPECT_EQ(r.exit_code, 0) << r.err;
#if defined(__linux__)
    // launchd has no readiness message and logs to the unified log.
    EXPECT_TRUE(contains(r.err, "<6>started")) << r.err;
    char buffer[32] = {};
    EXPECT_EQ(recv(fd, buffer, sizeof buffer, MSG_DONTWAIT), 7);
    EXPECT_STREQ(buffer, "READY=1");
#endif
    close(fd);
#endif
}

#if !defined(_WIN32)
// W2 with an own profile of small scripts, the libvirt test driver (Linux) and no Docker (TST-3).
TEST_F(Programs, VmService)
{
    const auto d = dir_.string();
    const auto script = [&](const std::string& name, const std::string& body) {
        std::ofstream(dir_ / name) << body << "\n";
        return "/bin/sh " + d + "/" + name;
    };
    const auto vmd = [&](std::vector<std::string> args) {
        args.insert(args.begin(), bin("wolngd"));
        return run(args);
    };
    ASSERT_EQ(vmd({"config", "set", "general", "listen", "47300"}).exit_code, 0);
    ASSERT_EQ(vmd({"config", "set", "host", "mac", "02:00:00:00:00:5F"}).exit_code, 0);
    ASSERT_EQ(vmd({"config", "set", "docker", "socket", d + "/none.sock"}).exit_code, 0);
    ASSERT_EQ(vmd({"config", "set", "relay", "forward", "127.0.0.1:47301"}).exit_code, 0);
#if defined(__linux__)
    ASSERT_EQ(vmd({"config", "set", "libvirt", "uri", "test:///default"}).exit_code, 0);
#endif
    ASSERT_EQ(
        vmd({"config", "set", "profile test", "list", script("list.sh", "printf '02:00:00:00:00:51\tvm1\tTest VM\n'")})
            .exit_code,
        0);
    ASSERT_EQ(vmd({"config", "set", "profile test", "status",
                   script("status.sh", "if [ -f " + d + "/on ]; then echo running; else echo off; fi")})
                  .exit_code,
              0);
    ASSERT_EQ(vmd({"config", "set", "profile test", "start",
                   script("start.sh", "echo \"$1 $2\" > " + d + "/on") + " {id} {name}"})
                  .exit_code,
              0);
    ASSERT_EQ(vmd({"config", "set", "profile test", "stop", script("stop.sh", "rm " + d + "/on")}).exit_code, 0);
    const auto listed = vmd({"target", "scan"});
    EXPECT_EQ(listed.exit_code, 0) << listed.err;
    EXPECT_TRUE(contains(listed.out, "test\tok\n")) << listed.out;
    EXPECT_TRUE(contains(listed.out, "docker-container\tunavailable\t")) << listed.out;
    EXPECT_TRUE(contains(listed.out, "test:vm1\tTest VM\t02:00:00:00:00:51\toff\n")) << listed.out;
#if defined(__linux__)
    EXPECT_TRUE(contains(listed.out, "libvirt\tok\n")) << listed.out;
    EXPECT_TRUE(contains(listed.out, "\ttest\t")) << listed.out;
#endif
    ASSERT_EQ(vmd({"key", "generate", "5"}).exit_code, 0);
    ASSERT_EQ(vmd({"target", "grant", "Test VM", "5"}).exit_code, 0);
    EXPECT_TRUE(contains(vmd({"target", "list"}).out, "test:vm1\tTest VM\t02:00:00:00:00:51\t5\tno\tok"));
    ASSERT_EQ(vmd({"target", "start-without-totp", "Test VM", "yes"}).exit_code, 0);
    const auto key = key_of("wolngd", "5");
    ASSERT_EQ(run({bin("wolng"), "key", "set", "5", key}).exit_code, 0);
    ASSERT_EQ(
        run({bin("wolng"), "target", "add", "vm", "02:00:00:00:00:51", "127.0.0.1:47300", "-keyid", "5"}).exit_code, 0);

    set_env("WOLNG_TEST_EXIT_AFTER_MS", "60000");
    auto service = start({bin("wolngd"), "run", "-log-level", "debug"});
    unset_env("WOLNG_TEST_EXIT_AFTER_MS");
    pause(2000);
    const auto wait_for = [&](bool on) {
        for (int i = 0; i < 50 && std::filesystem::exists(dir_ / "on") != on; ++i) {
            pause(100);
        }
        return std::filesystem::exists(dir_ / "on") == on;
    };
    EXPECT_EQ(run({bin("wolng"), "02:00:00:00:00:99", "127.0.0.1:47300"}).exit_code, 0); // relay (MACH-2)
    EXPECT_EQ(run({bin("wolng"), "vm"}).exit_code, 0);
    EXPECT_TRUE(wait_for(true));
    // Already running; without a password, as the same code again would be a replay (CHK-8).
    EXPECT_EQ(run({bin("wolng"), "02:00:00:00:00:51", "127.0.0.1:47300"}).exit_code, 0);
    EXPECT_EQ(run({bin("wolng"), "vm", "-action", "stop"}).exit_code, 0);
    EXPECT_TRUE(wait_for(false));
    EXPECT_EQ(run({bin("wolng"), "vm", "-action", "reset"}).exit_code, 0); // no command
    pause(500);
    stop_service(47300);
    const auto r = wait(service);
    EXPECT_EQ(r.exit_code, 0) << r.err;
    EXPECT_TRUE(contains(r.err, "cache_loaded platform=test machines=1")) << r.err;
    EXPECT_TRUE(contains(r.err, "info platform_unavailable platform=docker")) << r.err;
    EXPECT_TRUE(contains(r.err, "executed")) << r.err;
    EXPECT_TRUE(contains(r.err, "forwarded")) << r.err;
    EXPECT_TRUE(contains(r.err, "mac=02:00:00:00:00:99 to=127.0.0.1:473")) << r.err;
    EXPECT_TRUE(contains(r.err, "state_unchanged")) << r.err;
    EXPECT_TRUE(contains(r.err, "reason=action_not_supported")) << r.err;
    std::ifstream on_file(dir_ / "on");
    EXPECT_FALSE(on_file.is_open());
}
#endif

#if defined(_WIN32)
// W1 with Hyper-V switched off (no Hyper-V on CI, open question 1), an own profile and no Docker.
TEST_F(Programs, HyperVService)
{
    const auto script = [&](const std::string& name, const std::string& body) {
        std::ofstream(dir_ / name) << "@echo off\n" << body << "\n";
        return "cmd.exe /c \"" + (dir_ / name).string() + "\"";
    };
    const auto hv = [&](std::vector<std::string> args) {
        args.insert(args.begin(), bin("wolngd"));
        return run(args);
    };
    ASSERT_EQ(hv({"config", "set", "general", "listen", "47310"}).exit_code, 0);
    ASSERT_EQ(hv({"config", "set", "host", "mac", "02:00:00:00:00:6F"}).exit_code, 0);
    ASSERT_EQ(hv({"config", "set", "hyperv", "enabled", "no"}).exit_code, 0);
    ASSERT_EQ(hv({"config", "set", "docker", "socket", R"(\\.\pipe\wolng-none)"}).exit_code, 0);
    ASSERT_EQ(hv({"config", "set", "relay", "forward", "127.0.0.1:47311"}).exit_code, 0);
    const auto on = (dir_ / "on").string();
    ASSERT_EQ(hv({"config", "set", "profile test", "list", script("list.cmd", "echo 02:00:00:00:00:61\tvm1\tTest VM")})
                  .exit_code,
              0);
    ASSERT_EQ(hv({"config", "set", "profile test", "status",
                  script("status.cmd", "if exist \"" + on + "\" (echo running) else (echo stopped)")})
                  .exit_code,
              0);
    ASSERT_EQ(hv({"config", "set", "profile test", "start", script("start.cmd", "echo %1> \"" + on + "\"") + " {id}"})
                  .exit_code,
              0);
    ASSERT_EQ(hv({"config", "set", "profile test", "stop", script("stop.cmd", "del \"" + on + "\"")}).exit_code, 0);
    const auto listed = hv({"target", "scan"});
    EXPECT_EQ(listed.exit_code, 0) << listed.err;
    EXPECT_TRUE(contains(listed.out, "test\tok")) << listed.out;
    EXPECT_TRUE(contains(listed.out, "docker-container\tunavailable\t")) << listed.out;
    EXPECT_TRUE(contains(listed.out, "test:vm1\tTest VM\t02:00:00:00:00:61\tstopped")) << listed.out;
    EXPECT_FALSE(contains(listed.out, "hyperv:")) << listed.out;
    ASSERT_EQ(hv({"key", "generate", "6"}).exit_code, 0);
    ASSERT_EQ(hv({"target", "grant", "vm1", "6"}).exit_code, 0);
    const auto key = key_of("wolngd", "6");
    ASSERT_EQ(run({bin("wolng"), "key", "set", "6", key}).exit_code, 0);
    ASSERT_EQ(
        run({bin("wolng"), "target", "add", "vm", "02:00:00:00:00:61", "127.0.0.1:47310", "-keyid", "6"}).exit_code, 0);

    set_env("WOLNG_TEST_EXIT_AFTER_MS", "60000");
    auto service = start({bin("wolngd"), "run", "-log-level", "debug"});
    unset_env("WOLNG_TEST_EXIT_AFTER_MS");
    pause(2000);
    const auto wait_for = [&](bool exists) {
        for (int i = 0; i < 50 && std::filesystem::exists(on) != exists; ++i) {
            pause(100);
        }
        return std::filesystem::exists(on) == exists;
    };
    EXPECT_EQ(run({bin("wolng"), "02:00:00:00:00:99", "127.0.0.1:47310"}).exit_code, 0); // relay (MACH-2)
    EXPECT_EQ(run({bin("wolng"), "vm"}).exit_code, 0);
    EXPECT_TRUE(wait_for(true));
    EXPECT_EQ(run({bin("wolng"), "vm", "-action", "stop"}).exit_code, 0);
    EXPECT_TRUE(wait_for(false));
    pause(500);
    stop_service(47310);
    const auto r = wait(service);
    EXPECT_EQ(r.exit_code, 0) << r.err;
    EXPECT_TRUE(contains(r.err, "cache_loaded platform=test machines=1")) << r.err;
    EXPECT_TRUE(contains(r.err, "info platform_unavailable platform=docker")) << r.err;
    EXPECT_TRUE(contains(r.err, "executed")) << r.err;
    EXPECT_TRUE(contains(r.err, "forwarded")) << r.err;
    EXPECT_TRUE(contains(r.err, "mac=02:00:00:00:00:99 to=127.0.0.1:473")) << r.err;
}
#endif

namespace {

bool has_line(const std::string& log, const std::vector<std::string>& parts)
{
    for (const auto& line : split(log, '\n')) {
        bool all = true;
        for (const auto& p : parts) {
            all = all && contains(line, p);
        }
        if (all) {
            return true;
        }
    }
    return false;
}

std::size_t count_lines(const std::string& log, const std::vector<std::string>& parts)
{
    std::size_t n = 0;
    for (const auto& line : split(log, '\n')) {
        n += std::all_of(parts.begin(), parts.end(), [&](const std::string& p) { return contains(line, p); }) ? 1 : 0;
    }
    return n;
}

} // namespace

#if !defined(_WIN32)
// W2 against a stand-in daemon with recorded Engine API responses (TST-3a, macOS runners have no Docker).
TEST_F(Programs, DockerStandIn)
{
    if (run({"python3", "--version"}).exit_code != 0) {
        GTEST_SKIP() << "no python3";
    }
    const auto sock = (dir_ / "docker.sock").string();
    auto fake = start({"python3", std::string(WOLNG_SOURCE_DIR) + "/tests/integration/fake_docker.py", sock,
                       std::string(WOLNG_SOURCE_DIR) + "/tests/data/docker"});
    for (int i = 0; i < 50 && !std::filesystem::exists(sock); ++i) {
        pause(100);
    }
    ASSERT_TRUE(std::filesystem::exists(sock));
    const auto vmd = [&](std::vector<std::string> args) {
        args.insert(args.begin(), bin("wolngd"));
        return run(args);
    };
    ASSERT_EQ(vmd({"config", "set", "general", "listen", "47330"}).exit_code, 0);
    ASSERT_EQ(vmd({"config", "set", "host", "mac", "02:00:00:00:00:7F"}).exit_code, 0);
    ASSERT_EQ(vmd({"config", "set", "docker", "socket", sock}).exit_code, 0);
    const auto calls = (dir_ / "compose.log").string();
    ASSERT_EQ(vmd({"config", "set", "compose", "command",
                   "python3 " + std::string(WOLNG_SOURCE_DIR) + "/tests/integration/fake_compose.py " + calls})
                  .exit_code,
              0);
#if defined(__linux__)
    ASSERT_EQ(vmd({"config", "set", "libvirt", "enabled", "no"}).exit_code, 0);
#endif
    const auto listed = vmd({"target", "scan"});
    EXPECT_EQ(listed.exit_code, 0) << listed.err;
    EXPECT_TRUE(contains(listed.out, "docker-container\tok\n")) << listed.out;
    EXPECT_TRUE(contains(listed.out, "docker-compose\tok\n")) << listed.out;
    EXPECT_TRUE(contains(listed.out, "docker:web\tweb\t02:00:00:00:00:21,02:42:AC:12:00:02\trunning")) << listed.out;
    EXPECT_TRUE(contains(listed.out, "compose:demo\tdemo\t02:42:00:00:00:10\trunning")) << listed.out;
    ASSERT_EQ(vmd({"key", "generate", "3"}).exit_code, 0);
    ASSERT_EQ(vmd({"target", "grant", "web", "3"}).exit_code, 0);
    ASSERT_EQ(vmd({"target", "grant", "compose:demo", "3"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolng"), "key", "set", "3", key_of("wolngd", "3")}).exit_code, 0);

    set_env("WOLNG_TEST_EXIT_AFTER_MS", "60000");
    auto service = start({bin("wolngd"), "run", "-log-level", "debug"});
    unset_env("WOLNG_TEST_EXIT_AFTER_MS");
    pause(2000);
    EXPECT_EQ(run({bin("wolng"), "02:00:00:00:00:21", "127.0.0.1:47330", "-keyid", "3", "-action", "reset"}).exit_code,
              0);
    EXPECT_EQ(run({bin("wolng"), "02:00:00:00:00:21", "127.0.0.1:47330", "-keyid", "3"}).exit_code, 0);
    EXPECT_EQ(
        run({bin("wolng"), "02:42:00:00:00:10", "127.0.0.1:47330", "-keyid", "3", "-action", "shutdown-now"}).exit_code,
        0);
    pause(1500);
    stop_service(47330);
    const auto r = wait(service);
    EXPECT_EQ(r.exit_code, 0) << r.err;
    EXPECT_TRUE(has_line(r.err, {"executed", "target=docker:web", "action=reset"})) << r.err;
    EXPECT_TRUE(has_line(r.err, {"state_unchanged", "target=docker:web", "action=start"})) << r.err;
    EXPECT_TRUE(has_line(r.err, {"executed", "target=compose:demo"})) << r.err;
    std::ifstream compose_log(calls);
    const std::string compose_calls((std::istreambuf_iterator<char>(compose_log)), std::istreambuf_iterator<char>());
    EXPECT_TRUE(contains(compose_calls, "unix://" + sock + " version --short\n")) << compose_calls;
    EXPECT_TRUE(contains(compose_calls, " --project-directory /demo --project-name demo stop\n")) << compose_calls;

    const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::snprintf(addr.sun_path, sizeof addr.sun_path, "%s", sock.c_str());
    ASSERT_EQ(connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr), 0);
    const std::string quit = "POST /quit HTTP/1.1\r\nHost: docker\r\n\r\n";
    EXPECT_EQ(write(fd, quit.data(), quit.size()), static_cast<ssize_t>(quit.size()));
    char buffer[64];
    (void)read(fd, buffer, sizeof buffer);
    close(fd);
    EXPECT_EQ(wait(fake).exit_code, 0);
    std::ifstream requests(sock + ".log");
    const std::string seen((std::istreambuf_iterator<char>(requests)), std::istreambuf_iterator<char>());
    EXPECT_TRUE(contains(
        seen, "POST /v1.43/containers/f7ca42df0ea02e6a71457df2de1ce43cf823e4d16d76a5519dc8d1111e249816/restart?t=0"))
        << seen;
}
#endif

// W1/W2 against the Docker Engine of the runner (TST-3a). Runs only with WOLNG_DOCKER_IMAGE set to an
// image that has the command below (Linux busybox, Windows nanoserver); touches only its own containers.
TEST_F(Programs, DockerEngine)
{
    const char* image_env = std::getenv("WOLNG_DOCKER_IMAGE");
    if (image_env == nullptr || *image_env == '\0') {
        GTEST_SKIP() << "WOLNG_DOCKER_IMAGE not set";
    }
    const std::string image = image_env;
    const std::string program = "wolngd";
#if defined(_WIN32)
    const std::vector<std::string> command = {"ping", "-t", "localhost"};
#else
    const std::vector<std::string> command = {"sleep", "100000"};
#endif
    const auto id = std::to_string(process_id());
    const std::string labeled = "wolng-it-label-" + id;
    const std::string plain = "wolng-it-plain-" + id;
    const std::string fixed = "wolng-it-fixed-" + id;
    const std::string project = "wolngit" + id;
    const std::string db = project + "-db-1";
    const std::string app = project + "-app-1";
    const std::string conflict = "AA:BB:CC:DD:EE:FF";
    const std::vector<std::string> all = {labeled, plain, fixed, db, app};

    const auto docker = [&](std::vector<std::string> args) {
        args.insert(args.begin(), "docker");
        return run(args);
    };
    const auto create = [&](std::vector<std::string> args) {
        args.insert(args.begin(), {"create", "--stop-timeout", "1"});
        args.push_back(image);
        args.insert(args.end(), command.begin(), command.end());
        const auto r = docker(args);
        EXPECT_EQ(r.exit_code, 0) << r.err;
    };
    const auto state = [&](const std::string& name) {
        return std::string(trim(docker({"inspect", "-f", "{{.State.Status}}", name}).out));
    };
    const auto wait_state = [&](const std::string& name, const std::string& wanted) {
        for (int i = 0; i < 300 && state(name) != wanted; ++i) {
            pause(100);
        }
        return state(name);
    };
    const auto stack = dir_ / "stack";
    const auto compose = [&](std::vector<std::string> args) {
        args.insert(args.begin(), {"compose", "--project-directory", stack.string()});
        return docker(args);
    };
    const auto remove_all = [&] {
        for (const auto& name : all) {
            docker({"rm", "-f", name});
        }
        if (std::filesystem::exists(stack)) {
            compose({"down"});
        }
    };
    const auto tool = [&](std::vector<std::string> args) {
        args.insert(args.begin(), bin(program));
        return run(args);
    };
    const auto send = [&](const std::string& mac, const std::string& action) {
        EXPECT_EQ(run({bin("wolng"), mac, "127.0.0.1:47320", "-keyid", "4", "-action", action}).exit_code, 0);
    };

    remove_all();
    create({"--name", labeled, "--label", "de.mo2000.wolng.mac=02:00:00:00:A0:01," + conflict});
    create({"--name", plain});
    ASSERT_EQ(docker({"start", plain}).exit_code, 0);
#if !defined(_WIN32)
    create({"--name", fixed, "--mac-address", "02:00:00:00:a0:02"});
#endif
    // A stack from [compose] stacks, not up yet (COMP-2, COMP-3).
    std::filesystem::create_directories(stack);
    std::string service_command;
    for (const auto& part : command) {
        service_command += (service_command.empty() ? "" : ", ") + std::string("\"") + part + "\"";
    }
    std::ofstream(stack / "compose.yaml")
        << "name: " << project << "\nservices:\n"
        << "  db:\n    image: " << image << "\n    command: [" << service_command << "]\n    stop_grace_period: 1s\n"
        << "  app:\n    image: " << image << "\n    command: [" << service_command << "]\n"
        << "    stop_grace_period: 1s\n    depends_on: [db]\n"
        << "    labels:\n      de.mo2000.wolng.stack.mac: \"02:00:00:00:A0:03\"\n";
    const auto plain_mac = std::string(
        trim(docker({"inspect", "-f", "{{range .NetworkSettings.Networks}}{{.MacAddress}}{{end}}", plain}).out));

    ASSERT_EQ(tool({"config", "set", "general", "listen", "47320"}).exit_code, 0);
    ASSERT_EQ(tool({"config", "set", "host", "mac", "02:00:00:00:00:8F"}).exit_code, 0);
    ASSERT_EQ(tool({"config", "set", "machines", "shutdown_delay", "0"}).exit_code, 0);
    ASSERT_EQ(tool({"config", "set", "machines", "restart_delay", "0"}).exit_code, 0);
    ASSERT_EQ(tool({"config", "set", "compose", "stacks", stack.string()}).exit_code, 0);
#if defined(_WIN32)
    // Second owner of the conflicting MAC: a profile (no Hyper-V on runners, open question 1).
    ASSERT_EQ(tool({"config", "set", "hyperv", "enabled", "no"}).exit_code, 0);
    std::ofstream(dir_ / "list.cmd") << "@echo off\necho " << conflict << "\tother\tOther\n";
    ASSERT_EQ(tool({"config", "set", "profile other", "list", "cmd.exe /c \"" + (dir_ / "list.cmd").string() + "\""})
                  .exit_code,
              0);
#elif defined(__linux__)
    // The domain "test" of the libvirt test driver has this MAC.
    ASSERT_EQ(tool({"config", "set", "libvirt", "uri", "test:///default"}).exit_code, 0);
#endif
    const auto listed = tool({"target", "scan"});
    EXPECT_EQ(listed.exit_code, 0) << listed.err;
    EXPECT_TRUE(contains(listed.out, "docker-container\tok")) << listed.out;
    EXPECT_TRUE(contains(listed.out, "docker-compose\tok")) << listed.out;
    EXPECT_TRUE(contains(listed.out, "docker:" + labeled + "\t" + labeled + "\t02:00:00:00:A0:01," + conflict))
        << listed.out;
    EXPECT_TRUE(contains(listed.out, "compose:" + project + "\t" + project + "\t02:00:00:00:A0:03\tdown"))
        << listed.out;
#if !defined(_WIN32)
    EXPECT_TRUE(contains(listed.out, "docker:" + fixed + "\t" + fixed + "\t")) << listed.out;
    EXPECT_FALSE(plain_mac.empty());
#endif
    if (!plain_mac.empty()) {
        EXPECT_TRUE(contains(listed.out, format_mac(*parse_mac(plain_mac)))) << listed.out;
    }

    ASSERT_EQ(tool({"key", "generate", "4"}).exit_code, 0);
    for (const auto& target : {labeled, plain, "compose:" + project}) {
        ASSERT_EQ(tool({"target", "grant", target, "4"}).exit_code, 0) << target;
    }
    ASSERT_EQ(run({bin("wolng"), "key", "set", "4", key_of(program, "4")}).exit_code, 0);

    set_env("WOLNG_TEST_EXIT_AFTER_MS", "300000");
    auto service = start({bin(program), "run", "-log-level", "debug"});
    unset_env("WOLNG_TEST_EXIT_AFTER_MS");
    pause(3000);
    send("02:00:00:00:A0:01", "start");
    EXPECT_EQ(wait_state(labeled, "running"), "running");
    send("02:00:00:00:A0:01", "restart");
    pause(3000);
    send("02:00:00:00:A0:01", "stop");
    EXPECT_EQ(wait_state(labeled, "exited"), "exited");
    send("02:00:00:00:A0:01", "reset");
    send("02:00:00:00:A0:03", "start");
    EXPECT_EQ(wait_state(db, "running"), "running");
    EXPECT_EQ(wait_state(app, "running"), "running");
    send("02:00:00:00:A0:03", "shutdown");
    EXPECT_EQ(wait_state(app, "exited"), "exited");
    EXPECT_EQ(wait_state(db, "exited"), "exited");
    // After down the stack is still a target and starts again (COMP-3).
    EXPECT_EQ(compose({"down"}).exit_code, 0);
    next_time_step();
    send("02:00:00:00:A0:03", "start");
    EXPECT_EQ(wait_state(app, "running"), "running");
    if (!plain_mac.empty()) {
        send(plain_mac, "shutdown-now");
        EXPECT_EQ(wait_state(plain, "exited"), "exited");
    }
    send(conflict, "start");
    pause(1500);
    stop_service(47320);
    const auto r = wait(service);
    EXPECT_EQ(r.exit_code, 0) << r.err;
    const auto& log = r.err;
    EXPECT_TRUE(has_line(log, {"executed", "target=docker:" + labeled, "action=start"})) << log;
    EXPECT_TRUE(has_line(log, {"executed", "target=docker:" + labeled, "action=restart"})) << log;
    EXPECT_TRUE(has_line(log, {"executed", "target=docker:" + labeled, "action=stop"})) << log;
    EXPECT_TRUE(has_line(log, {"state_unchanged", "target=docker:" + labeled, "action=reset"})) << log;
    EXPECT_TRUE(has_line(log, {"executed", "target=compose:" + project, "action=start"})) << log;
    EXPECT_TRUE(has_line(log, {"executed", "target=compose:" + project, "action=shutdown"})) << log;
    EXPECT_EQ(count_lines(log, {"executed", "target=compose:" + project, "action=start"}), 2U) << log;
    EXPECT_TRUE(has_line(log, {"mac_conflict", "mac=" + conflict})) << log;

    // A container created again under its name keeps its grant (TGT-2); removed, it is missing (TGT-4).
    docker({"rm", "-f", labeled});
    create({"--name", labeled, "--label", "de.mo2000.wolng.mac=02:00:00:00:A0:01"});
    EXPECT_TRUE(has_line(tool({"target", "list"}).out, {"docker:" + labeled, "\t4\t", "\tok"}));
    docker({"rm", "-f", labeled});
    EXPECT_TRUE(has_line(tool({"target", "list"}).out, {"docker:" + labeled, "\t4\t", "\tmissing"}));
    remove_all();
}

#if defined(__linux__)
// Action update against a local registry (UPD-2, UPD-3). Linux only: there is no registry image for Windows.
TEST_F(Programs, DockerUpdate)
{
    const char* image_env = std::getenv("WOLNG_DOCKER_IMAGE");
    if (image_env == nullptr || *image_env == '\0') {
        GTEST_SKIP() << "WOLNG_DOCKER_IMAGE not set";
    }
    const std::string image = image_env;
    const auto id = std::to_string(process_id());
    const std::string registry = "wolng-it-registry-" + id;
    const std::string single = "wolng-it-update-" + id;
    const std::string seed = "wolng-it-seed-" + id;
    const std::string project = "wolngup" + id;
    const auto stack = dir_ / "stack";
    const auto docker = [&](std::vector<std::string> args) {
        args.insert(args.begin(), "docker");
        return run(args);
    };
    const auto compose = [&](std::vector<std::string> args) {
        args.insert(args.begin(), {"compose", "--project-directory", stack.string()});
        return docker(args);
    };
    const auto inspect = [&](const std::string& format, const std::string& name) {
        return std::string(trim(docker({"inspect", "-f", format, name}).out));
    };
    const auto remove_all = [&] {
        for (const auto& name : {single, seed, registry}) {
            docker({"rm", "-f", name});
        }
        if (std::filesystem::exists(stack)) {
            compose({"down"});
        }
    };
    remove_all();

    // The mirror has a request quota; Docker Hub is the fallback.
    if (docker({"run", "-d", "--name", registry, "-p", "127.0.0.1::5000", "mirror.gcr.io/library/registry:2"})
            .exit_code != 0) {
        docker({"rm", "-f", registry});
        ASSERT_EQ(docker({"run", "-d", "--name", registry, "-p", "127.0.0.1::5000", "docker.io/library/registry:2"})
                      .exit_code,
                  0);
    }
    const auto port = std::string(trim(docker({"port", registry, "5000"}).out));
    ASSERT_FALSE(port.empty());
    const auto reference = "localhost:" + port.substr(port.rfind(':') + 1) + "/wolngit" + id;
    // A new version of the image: its default environment changes.
    const auto publish = [&](const std::string& version) {
        docker({"rm", "-f", seed});
        EXPECT_EQ(docker({"create", "--name", seed, image}).exit_code, 0);
        EXPECT_EQ(docker({"commit", "--change", "ENV WOLNG_V=" + version, seed, reference}).exit_code, 0);
        for (int i = 0; i < 50 && docker({"push", "-q", reference}).exit_code != 0; ++i) {
            pause(200);
        }
    };
    publish("1");
    ASSERT_EQ(docker({"run", "-d", "--name", single, "--stop-timeout", "1", "--mac-address", "02:00:00:00:a0:11",
                      "--label", "de.mo2000.wolng.mac=02:00:00:00:A0:11", "-e", "OWN=1", reference, "sleep", "100000"})
                  .exit_code,
              0);
    std::filesystem::create_directories(stack);
    std::ofstream(stack / "compose.yaml")
        << "name: " << project << "\nservices:\n"
        << "  app:\n    image: " << reference << "\n    command: [\"sleep\", \"100000\"]\n    stop_grace_period: 1s\n"
        << "    labels:\n      de.mo2000.wolng.stack.mac: \"02:00:00:00:A0:12\"\n";
    ASSERT_EQ(compose({"up", "-d"}).exit_code, 0);
    const auto app = project + "-app-1";
    const auto old_id = inspect("{{.Id}}", single);
    publish("2");

    const std::string program = "wolngd";
    const auto tool = [&](std::vector<std::string> args) {
        args.insert(args.begin(), bin(program));
        return run(args);
    };
    ASSERT_EQ(tool({"config", "set", "general", "listen", "47330"}).exit_code, 0);
    ASSERT_EQ(tool({"config", "set", "host", "mac", "02:00:00:00:00:8E"}).exit_code, 0);
    ASSERT_EQ(tool({"config", "set", "compose", "stacks", stack.string()}).exit_code, 0);
    ASSERT_EQ(tool({"key", "generate", "5"}).exit_code, 0);
    for (const auto& target : {single, "compose:" + project}) {
        ASSERT_EQ(tool({"target", "grant", target, "5"}).exit_code, 0) << target;
    }
    ASSERT_EQ(run({bin("wolng"), "key", "set", "5", key_of(program, "5")}).exit_code, 0);
    const auto send = [&](const std::string& mac) {
        EXPECT_EQ(run({bin("wolng"), mac, "127.0.0.1:47330", "-keyid", "5", "-action", "update"}).exit_code, 0);
    };
    const auto wait_for = [&](const std::function<bool()>& done) {
        for (int i = 0; i < 600 && !done(); ++i) {
            pause(100);
        }
        return done();
    };

    set_env("WOLNG_TEST_EXIT_AFTER_MS", "300000");
    auto service = start({bin(program), "run", "-log-level", "debug"});
    unset_env("WOLNG_TEST_EXIT_AFTER_MS");
    pause(3000);
    send("02:00:00:00:A0:11");
    EXPECT_TRUE(wait_for([&] {
        const auto now = inspect("{{.Id}}", single);
        return !now.empty() && now != old_id && inspect("{{.State.Status}}", single) == "running";
    }));
    next_time_step();
    send("02:00:00:00:A0:11");
    send("02:00:00:00:A0:12");
    EXPECT_TRUE(wait_for([&] { return contains(inspect("{{.Config.Env}}", app), "WOLNG_V=2"); }));
    pause(2000);
    stop_service(47330);
    const auto r = wait(service);
    EXPECT_EQ(r.exit_code, 0) << r.err;
    const auto& log = r.err;
    EXPECT_TRUE(has_line(log, {"executed", "target=docker:" + single, "action=update"})) << log;
    EXPECT_TRUE(has_line(log, {"state_unchanged", "target=docker:" + single, "state=up_to_date"})) << log;
    EXPECT_TRUE(has_line(log, {"executed", "target=compose:" + project, "action=update"})) << log;
    // The new container keeps its own settings and its MAC and takes the defaults of the new image.
    const auto env = inspect("{{.Config.Env}}", single);
    EXPECT_TRUE(contains(env, "OWN=1")) << env;
    EXPECT_TRUE(contains(env, "WOLNG_V=2")) << env;
    EXPECT_FALSE(contains(env, "WOLNG_V=1")) << env;
    EXPECT_EQ(inspect("{{range .NetworkSettings.Networks}}{{.MacAddress}}{{end}}", single), "02:00:00:00:a0:11");
    EXPECT_EQ(inspect("{{index .Config.Labels \"de.mo2000.wolng.mac\"}}", single), "02:00:00:00:A0:11");
    EXPECT_NE(docker({"inspect", single + "-wolng-old"}).exit_code, 0);
    remove_all();
}

// docker-portainer against Portainer CE (PORT-5, TST-3a). Linux only, like the CI runner with Docker.
TEST_F(Programs, Portainer)
{
    const char* image_env = std::getenv("WOLNG_DOCKER_IMAGE");
    if (image_env == nullptr || *image_env == '\0') {
        GTEST_SKIP() << "WOLNG_DOCKER_IMAGE not set";
    }
    const std::string image = image_env;
    const auto id = std::to_string(process_id());
    const std::string portainer = "wolng-it-portainer-" + id;
    const std::string stack = "wolngpt" + id;
    const auto docker = [&](std::vector<std::string> args) {
        args.insert(args.begin(), "docker");
        return run(args);
    };
    const auto state = [&] {
        return std::string(trim(docker({"inspect", "-f", "{{.State.Status}}", stack + "-app-1"}).out));
    };
    const auto wait_state = [&](const std::string& wanted) {
        for (int i = 0; i < 600 && state() != wanted; ++i) {
            pause(100);
        }
        return state();
    };
    const auto remove_all = [&] {
        docker({"rm", "-f", portainer});
        const auto ids = docker({"ps", "-aq", "--filter", "label=com.docker.compose.project=" + stack}).out;
        for (const auto& c : split(ids, '\n')) {
            if (!trim(c).empty()) {
                docker({"rm", "-f", std::string(trim(c))});
            }
        }
    };
    remove_all();

    const std::string password = "wolng-it-" + id + "-portainer";
    std::ofstream(dir_ / "portainer-password") << password;
    const std::vector<std::string> args = {"run",    "-d",
                                           "--name", portainer,
                                           "-p",     "127.0.0.1::9443",
                                           "-v",     "/var/run/docker.sock:/var/run/docker.sock",
                                           "-v",     (dir_ / "portainer-password").string() + ":/run/password:ro"};
    const auto run_portainer = [&](const std::string& from) {
        auto a = args;
        a.insert(a.end(), {from, "--admin-password-file", "/run/password"});
        return docker(a).exit_code == 0;
    };
    // The mirror has a request quota; Docker Hub is the fallback.
    if (!run_portainer("mirror.gcr.io/portainer/portainer-ce:lts")) {
        docker({"rm", "-f", portainer});
        ASSERT_TRUE(run_portainer("docker.io/portainer/portainer-ce:lts"));
    }
    const auto port = std::string(trim(docker({"port", portainer, "9443"}).out));
    ASSERT_FALSE(port.empty());
    const auto url = "https://127.0.0.1:" + port.substr(port.rfind(':') + 1);
    const auto curl = [&](std::vector<std::string> a) {
        a.insert(a.begin(), {"curl", "-sk", "--max-time", "60"});
        return run(a).out;
    };
    for (int i = 0; i < 300 && !contains(curl({url + "/api/system/status"}), "Version"); ++i) {
        pause(200);
    }
    const auto field = [](const std::string& json, const std::string& name) {
        const auto key = "\"" + name + "\":\"";
        const auto at = json.find(key);
        return at == std::string::npos
                   ? std::string()
                   : json.substr(at + key.size(), json.find('"', at + key.size()) - at - key.size());
    };
    const auto jwt = field(curl({"-X", "POST", url + "/api/auth", "-H", "Content-Type: application/json", "-d",
                                 R"({"Username":"admin","Password":")" + password + "\"}"}),
                           "jwt");
    ASSERT_FALSE(jwt.empty());
    const auto bearer = "Authorization: Bearer " + jwt;
    curl({"-X", "POST", url + "/api/endpoints", "-H", bearer, "-F", "Name=local", "-F", "EndpointCreationType=1"});
    const auto api_key =
        field(curl({"-X", "POST", url + "/api/users/1/tokens", "-H", bearer, "-H", "Content-Type: application/json",
                    "-d", R"({"description":"wolng","password":")" + password + "\"}"}),
              "rawAPIKey");
    ASSERT_FALSE(api_key.empty());
    const auto file = "services:\\n  app:\\n    image: " + image +
                      "\\n    command: [\\\"sleep\\\", \\\"100000\\\"]\\n    stop_grace_period: 1s\\n    labels:\\n"
                      "      - \\\"de.mo2000.wolng.stack.mac=02:00:00:00:A0:21\\\"\\n";
    const auto created =
        curl({"-X", "POST", url + "/api/stacks/create/standalone/string?endpointId=1", "-H", "X-API-Key: " + api_key,
              "-H", "Content-Type: application/json", "-d",
              R"({"name":")" + stack + R"(","stackFileContent":")" + file + R"(","env":[{"name":"A","value":"1"}]})"});
    ASSERT_TRUE(contains(created, "\"Name\":\"" + stack + "\"")) << created;
    EXPECT_EQ(wait_state("running"), "running");
    pause(3000);

    const std::string program = "wolngd";
    const auto tool = [&](std::vector<std::string> a) {
        a.insert(a.begin(), bin(program));
        return run(a);
    };
    ASSERT_EQ(tool({"config", "set", "general", "listen", "47340"}).exit_code, 0);
    ASSERT_EQ(tool({"config", "set", "host", "mac", "02:00:00:00:00:8D"}).exit_code, 0);
    ASSERT_EQ(tool({"config", "set", "portainer", "url", url}).exit_code, 0);
    ASSERT_EQ(tool({"config", "set", "portainer", "verify_tls", "no"}).exit_code, 0);
    ASSERT_EQ(tool({"secret", "set", "portainer", api_key}).exit_code, 0);
    const auto listed = tool({"target", "scan"});
    EXPECT_TRUE(contains(listed.out, "docker-portainer\tok")) << listed.out << listed.err;
    EXPECT_TRUE(contains(listed.out, "portainer:1/" + stack + "\t" + stack + "\t02:00:00:00:A0:21\trunning"))
        << listed.out;
    ASSERT_EQ(tool({"key", "generate", "6"}).exit_code, 0);
    ASSERT_EQ(tool({"target", "grant", "portainer:1/" + stack, "6"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolng"), "key", "set", "6", key_of(program, "6")}).exit_code, 0);
    const auto send = [&](const std::string& action) {
        EXPECT_EQ(
            run({bin("wolng"), "02:00:00:00:A0:21", "127.0.0.1:47340", "-keyid", "6", "-action", action}).exit_code, 0);
    };

    set_env("WOLNG_TEST_EXIT_AFTER_MS", "300000");
    auto service = start({bin(program), "run", "-log-level", "debug"});
    unset_env("WOLNG_TEST_EXIT_AFTER_MS");
    pause(3000);
    send("shutdown-now");
    // Portainer stops a stack with compose down: the container goes.
    EXPECT_EQ(wait_state(""), "");
    pause(2000);
    send("start");
    EXPECT_EQ(wait_state("running"), "running");
    pause(3000);
    send("update");
    pause(5000);
    send("stop");
    pause(1000);
    stop_service(47340);
    const auto r = wait(service);
    EXPECT_EQ(r.exit_code, 0) << r.err;
    const auto& log = r.err;
    const auto target = "target=portainer:1/" + stack;
    EXPECT_TRUE(has_line(log, {"executed", target, "action=shutdown-now"})) << log;
    EXPECT_TRUE(has_line(log, {"executed", target, "action=start"})) << log;
    EXPECT_TRUE(has_line(log, {"executed", target, "action=update"})) << log;
    EXPECT_TRUE(has_line(log, {"discarded", target, "reason=action_not_supported"})) << log;
    EXPECT_EQ(wait_state("running"), "running");

    // A rejected key makes the module unavailable.
    ASSERT_EQ(tool({"secret", "set", "portainer", "wrong"}).exit_code, 0);
    const auto rejected = tool({"target", "scan"});
    EXPECT_FALSE(contains(rejected.out, "docker-portainer\tok")) << rejected.out;
    remove_all();
}
#endif

TEST_F(Programs, StartupWindow)
{
    ASSERT_EQ(run({bin("wolngd"), "key", "generate", "3"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolngd"), "target", "grant", "host", "3"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolngd"), "config", "set", "general", "listen", "47150"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolngd"), "config", "set", "host", "mac", "02:00:00:00:00:51"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolng"), "key", "set", "3", key_of("wolngd", "3")}).exit_code, 0);

    unset_env("WOLNG_TEST_STARTUP_WINDOW_S");
    set_env("WOLNG_TEST_EXIT_AFTER_MS", "60000");
    auto service = start({bin("wolngd"), "run"});
    unset_env("WOLNG_TEST_EXIT_AFTER_MS");
    pause(2000);
    EXPECT_EQ(
        run({bin("wolng"), "02:00:00:00:00:51", "127.0.0.1:47150", "-keyid", "3", "-action", "shutdown"}).exit_code, 0);
    pause(500);
    stop_service(47150);
    const auto r = wait(service);
    EXPECT_TRUE(contains(r.err, "reason=startup_window")) << r.err;
    EXPECT_FALSE(contains(r.err, "pending_scheduled")) << r.err;
}
