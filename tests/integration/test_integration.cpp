// SPDX-License-Identifier: AGPL-3.0-or-later
// End-to-end tests with the built programs over loopback (TST-2). Host actions are only logged
// (WOLNG_TEST_HOOKS); the store lives in a test directory or HKCU test key (WOLNG_TEST_ROOT).

#include "core/text.hpp"
#include "platform/platform.hpp"

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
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
        set_env("WOLNG_TEST_ROOT", root_);
        unset_env("WOLNG_TEST_EXIT_AFTER_MS");
    }

    void TearDown() override
    {
#if defined(_WIN32)
        run({"reg", "delete", "HKCU\\Software\\" + root_, "/f"});
        run({"reg", "delete", "HKCU\\Software\\" + root_ + "B", "/f"});
#endif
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
#if defined(_WIN32)
    for (const auto* p : {"wolng", "wolng-hostd", "wolng-relay", "wolng-hyperv"}) {
#else
    for (const auto* p : {"wolng", "wolng-hostd", "wolng-relay", "wolng-vmd"}) {
#endif
        const auto v = run({bin(p), "version"});
        EXPECT_EQ(v.exit_code, 0) << p;
        EXPECT_TRUE(contains(v.out, std::string(p) + " ")) << v.out;
        EXPECT_EQ(run({bin(p), "help"}).exit_code, 0);
        EXPECT_EQ(run({bin(p), "--bogus"}).exit_code, 2);
    }
}

TEST_F(Programs, SenderToHostService)
{
    ASSERT_EQ(run({bin("wolng-hostd"), "key", "generate", "5", "-comment", "it"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolng-hostd"), "target", "grant", "host", "5"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolng-hostd"), "config", "set", "general", "listen", "47100"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolng-hostd"), "config", "set", "host", "mac", "02:00:00:00:00:31"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolng-hostd"), "config", "set", "general", "log_level", "debug"}).exit_code, 0);
    EXPECT_EQ(run({bin("wolng-hostd"), "config", "check"}).exit_code, 0);
    const auto key = key_of("wolng-hostd", "5");
    ASSERT_EQ(key.size(), 32U);
    ASSERT_EQ(run({bin("wolng"), "key", "set", "5", key}).exit_code, 0);
    ASSERT_EQ(
        run({bin("wolng"), "target", "add", "self", "02:00:00:00:00:31", "127.0.0.1:47100", "-keyid", "5"}).exit_code,
        0);

    set_env("WOLNG_TEST_EXIT_AFTER_MS", "60000");
    auto service = start({bin("wolng-hostd"), "run"});
    unset_env("WOLNG_TEST_EXIT_AFTER_MS");
    pause(2000);
    EXPECT_EQ(run({bin("wolng"), "self", "-action", "shutdown"}).exit_code, 0);
    EXPECT_EQ(run({bin("wolng"), "02:00:00:00:00:31", "[::1]:47100", "-keyid", "5"}).exit_code, 0);
    EXPECT_EQ(run({bin("wolng"), "self", "-action", "stop"}).exit_code, 0);
    EXPECT_EQ(run({bin("wolng"), "self", "-action", "shutdown-now"}).exit_code, 0);
    EXPECT_EQ(run({bin("wolng"), "02:00:00:00:00:31", "127.0.0.1", "-port", "47100"}).exit_code, 0);
    EXPECT_EQ(run({bin("wolng-hostd"), "config", "set", "host", "restart_delay", "0"}).exit_code, 0);
    pause(3000);
    EXPECT_EQ(run({bin("wolng"), "self", "-action", "restart"}).exit_code, 0);
    send_text(47100, "WOLNG_TEST_RELOAD");
    pause(500);
    stop_service(47100);
    const auto r = wait(service);
    EXPECT_EQ(r.exit_code, 0) << r.err;
    const auto& log = r.err;
    EXPECT_TRUE(contains(log, " info started ")) << log;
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
    EXPECT_EQ(run({bin("wolng-hostd"), "key", "set", "9", "-"}).exit_code, 1);
    EXPECT_EQ(run({bin("wolng"), "key", "set", "9", "-"}).exit_code, 1);
    // Without the test root the real administrator check applies; the result depends on the account.
    unset_env("WOLNG_TEST_ROOT");
    EXPECT_EQ(run({bin("wolng-hostd"), "version"}).exit_code, 0);
    const auto listed = run({bin("wolng-hostd"), "target", "list"});
    // English or German message, depending on the UI language.
    EXPECT_TRUE(listed.exit_code == 0 || contains(listed.err, "dministrator")) << listed.err;
    set_env("WOLNG_TEST_ROOT", root_);
}

TEST_F(Programs, RelayChainToHostService)
{
    ASSERT_EQ(run({bin("wolng-hostd"), "key", "generate", "7"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolng-hostd"), "target", "grant", "host", "7"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolng-hostd"), "config", "set", "general", "listen", "47110"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolng-hostd"), "config", "set", "host", "mac", "02:00:00:00:00:41"}).exit_code, 0);
    const auto key = key_of("wolng-hostd", "7");

    // The relay shares the store root on Linux/macOS (one key file per host) and the registry root.
    ASSERT_EQ(run({bin("wolng-relay"), "target", "grant", "02:00:00:00:00:41", "7"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolng-relay"), "config", "set", "general", "listen", "47111"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolng-relay"), "config", "set", "host", "mac", "02:00:00:00:00:42"}).exit_code, 0);
    ASSERT_EQ(
        run({bin("wolng-relay"), "config", "set", "relay", "forward", "127.0.0.1:47110,127.0.0.1:47111"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolng-relay"), "config", "set", "relay", "protect_mode", "include"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolng-relay"), "config", "set", "relay", "protect", "02:00:00:00:00:41"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolng-relay"), "config", "set", "relay", "strip_password", "yes"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolng-relay"), "target", "start-without-totp", "host", "no"}).exit_code, 0);
    EXPECT_EQ(run({bin("wolng-relay"), "config", "show"}).exit_code, 0);
    EXPECT_EQ(run({bin("wolng-relay"), "target", "list"}).exit_code, 0);
    ASSERT_EQ(run({bin("wolng"), "key", "set", "7", key}).exit_code, 0);

    set_env("WOLNG_TEST_EXIT_AFTER_MS", "60000");
    auto host = start({bin("wolng-hostd"), "run", "-log-level", "debug"});
    auto relay = start({bin("wolng-relay"), "run", "-log-level", "debug"});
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

TEST_F(Programs, StartFailures)
{
    ASSERT_EQ(run({bin("wolng-hostd"), "config", "set", "general", "listen", "47120"}).exit_code, 0);
    set_env("WOLNG_TEST_EXIT_AFTER_MS", "60000");
    auto a = start({bin("wolng-hostd"), "run"});
    pause(2000);
    // Second instance on the same port: no socket (NET-4), exit 1.
    const auto b = run({bin("wolng-hostd"), "run"});
    unset_env("WOLNG_TEST_EXIT_AFTER_MS");
    EXPECT_EQ(b.exit_code, 1);
    EXPECT_TRUE(contains(b.err, "listen_failed")) << b.err;
    stop_service(47120);
    EXPECT_EQ(wait(a).exit_code, 0);
#if !defined(_WIN32)
    std::ofstream(root_ + "/wolng-hostd.conf") << "[general]\nlisten = nonsense\n";
    std::filesystem::permissions(root_ + "/wolng-hostd.conf",
                                 std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);
    const auto c = run({bin("wolng-hostd"), "run"});
    EXPECT_EQ(c.exit_code, 1);
    EXPECT_TRUE(contains(c.err, "config_invalid")) << c.err;
    EXPECT_EQ(run({bin("wolng-hostd"), "config", "check"}).exit_code, 1);
#endif
}

TEST_F(Programs, ServiceMode)
{
#if defined(_WIN32)
    const auto r = run({bin("wolng-hostd"), "service"});
    EXPECT_EQ(r.exit_code, 1);
    EXPECT_TRUE(contains(r.err, "1063")) << r.err;
#else
    ASSERT_EQ(run({bin("wolng-hostd"), "config", "set", "general", "listen", "47130"}).exit_code, 0);
    const auto path = (dir_ / "notify").string();
    const int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::snprintf(addr.sun_path, sizeof addr.sun_path, "%s", path.c_str());
    ASSERT_EQ(bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr), 0);
    set_env("NOTIFY_SOCKET", path);
    // The safety timer ends this one: the readiness message is what is tested.
    set_env("WOLNG_TEST_EXIT_AFTER_MS", "1500");
    const auto r = run({bin("wolng-hostd"), "service"});
    unset_env("NOTIFY_SOCKET");
    unset_env("WOLNG_TEST_EXIT_AFTER_MS");
    EXPECT_EQ(r.exit_code, 0) << r.err;
    EXPECT_TRUE(contains(r.err, "<6>started")) << r.err;
    char buffer[32] = {};
    EXPECT_EQ(recv(fd, buffer, sizeof buffer, MSG_DONTWAIT), 7);
    EXPECT_STREQ(buffer, "READY=1");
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
        args.insert(args.begin(), bin("wolng-vmd"));
        return run(args);
    };
    ASSERT_EQ(vmd({"config", "set", "general", "listen", "47300"}).exit_code, 0);
    ASSERT_EQ(vmd({"config", "set", "host", "mac", "02:00:00:00:00:5F"}).exit_code, 0);
    ASSERT_EQ(vmd({"config", "set", "docker", "socket", d + "/none.sock"}).exit_code, 0);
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
    const auto listed = vmd({"machine", "list"});
    EXPECT_EQ(listed.exit_code, 0) << listed.err;
    EXPECT_TRUE(contains(listed.out, "test\tok\n")) << listed.out;
    EXPECT_TRUE(contains(listed.out, "docker\tunavailable\t")) << listed.out;
    EXPECT_TRUE(contains(listed.out, "test:vm1\tTest VM\t02:00:00:00:00:51\toff\n")) << listed.out;
#if defined(__linux__)
    EXPECT_TRUE(contains(listed.out, "libvirt\tok\n")) << listed.out;
    EXPECT_TRUE(contains(listed.out, "\ttest\t")) << listed.out;
#endif
    ASSERT_EQ(vmd({"key", "generate", "5"}).exit_code, 0);
    ASSERT_EQ(vmd({"target", "grant", "Test VM", "5"}).exit_code, 0);
    EXPECT_TRUE(contains(vmd({"target", "list"}).out, "test:vm1\tTest VM\t02:00:00:00:00:51\t5\tno\tok"));
    const auto key = key_of("wolng-vmd", "5");
    ASSERT_EQ(run({bin("wolng"), "key", "set", "5", key}).exit_code, 0);
    ASSERT_EQ(
        run({bin("wolng"), "target", "add", "vm", "02:00:00:00:00:51", "127.0.0.1:47300", "-keyid", "5"}).exit_code, 0);

    set_env("WOLNG_TEST_EXIT_AFTER_MS", "60000");
    auto service = start({bin("wolng-vmd"), "run", "-log-level", "debug"});
    unset_env("WOLNG_TEST_EXIT_AFTER_MS");
    pause(2000);
    const auto wait_for = [&](bool on) {
        for (int i = 0; i < 50 && std::filesystem::exists(dir_ / "on") != on; ++i) {
            pause(100);
        }
        return std::filesystem::exists(dir_ / "on") == on;
    };
    EXPECT_EQ(run({bin("wolng"), "vm"}).exit_code, 0);
    EXPECT_TRUE(wait_for(true));
    EXPECT_EQ(run({bin("wolng"), "vm"}).exit_code, 0); // already running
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
        args.insert(args.begin(), bin("wolng-hyperv"));
        return run(args);
    };
    ASSERT_EQ(hv({"config", "set", "general", "listen", "47310"}).exit_code, 0);
    ASSERT_EQ(hv({"config", "set", "host", "mac", "02:00:00:00:00:6F"}).exit_code, 0);
    ASSERT_EQ(hv({"config", "set", "hyperv", "enabled", "no"}).exit_code, 0);
    ASSERT_EQ(hv({"config", "set", "docker", "socket", R"(\\.\pipe\wolng-none)"}).exit_code, 0);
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
    const auto listed = hv({"machine", "list"});
    EXPECT_EQ(listed.exit_code, 0) << listed.err;
    EXPECT_TRUE(contains(listed.out, "test\tok")) << listed.out;
    EXPECT_TRUE(contains(listed.out, "docker\tunavailable\t")) << listed.out;
    EXPECT_TRUE(contains(listed.out, "test:vm1\tTest VM\t02:00:00:00:00:61\tstopped")) << listed.out;
    EXPECT_FALSE(contains(listed.out, "hyperv")) << listed.out;
    ASSERT_EQ(hv({"key", "generate", "6"}).exit_code, 0);
    ASSERT_EQ(hv({"target", "grant", "vm1", "6"}).exit_code, 0);
    const auto key = key_of("wolng-hyperv", "6");
    ASSERT_EQ(run({bin("wolng"), "key", "set", "6", key}).exit_code, 0);
    ASSERT_EQ(
        run({bin("wolng"), "target", "add", "vm", "02:00:00:00:00:61", "127.0.0.1:47310", "-keyid", "6"}).exit_code, 0);

    set_env("WOLNG_TEST_EXIT_AFTER_MS", "60000");
    auto service = start({bin("wolng-hyperv"), "run", "-log-level", "debug"});
    unset_env("WOLNG_TEST_EXIT_AFTER_MS");
    pause(2000);
    const auto wait_for = [&](bool exists) {
        for (int i = 0; i < 50 && std::filesystem::exists(on) != exists; ++i) {
            pause(100);
        }
        return std::filesystem::exists(on) == exists;
    };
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
}
#endif
