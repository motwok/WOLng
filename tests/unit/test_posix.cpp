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

#if !defined(_WIN32)

#include "core/secret.hpp"
#include "core/text.hpp"
#include "platform/console.hpp"
#include "platform/host_hooks.hpp"
#include "platform/posix/api.hpp"
#include "platform/posix/file_store.hpp"
#include "platform/posix/host_posix.hpp"
#include "platform/posix/loop.hpp"
#include "platform/posix/module_loader.hpp"
#include "platform/posix/sockaddr.hpp"
#include "unit/fakes.hpp"

#include <gtest/gtest.h>

#include <netinet/in.h>
#include <pthread.h>
#include <sys/un.h>

#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <thread>

#if defined(__linux__)
#include "platform/linux/api.hpp"
#include "platform/linux/translator_linux.hpp"

#include <clocale>
#include <filesystem>
#elif defined(__APPLE__)
#include "platform/macos/api.hpp"
#include "platform/macos/host_macos.hpp"

#include <filesystem>
#endif

using namespace wolng;
using namespace wolng::test;

namespace {

std::string make_temp_dir()
{
    char path[] = "/tmp/wolngXXXXXX";
    const char* dir = mkdtemp(path);
    return dir != nullptr ? dir : "";
}

int failing_open(const char*, int, ...)
{
    errno = EACCES;
    return -1;
}

void write_text(const std::string& path, const std::string& text, mode_t mode = 0600)
{
    std::ofstream(path) << text;
    chmod(path.c_str(), mode);
}

struct Posix : ::testing::Test {
    PosixApi saved_posix = posix_api();
#if defined(__linux__)
    LinuxApi saved_linux = linux_api();
#elif defined(__APPLE__)
    MacApi saved_mac = mac_api();
#endif
    std::string dir = make_temp_dir();

    void TearDown() override
    {
        posix_api() = saved_posix;
#if defined(__linux__)
        linux_api() = saved_linux;
#elif defined(__APPLE__)
        mac_api() = saved_mac;
#endif
        std::system(("rm -rf " + dir).c_str());
    }

    static PosixLoop& posix(EventLoop& loop) { return static_cast<PosixLoop&>(loop); }

    // kqueue sees only signals sent to the process, signalfd only those to the blocking thread.
    static void signal_self(int s)
    {
#if defined(__APPLE__)
        kill(getpid(), s);
#else
        raise(s);
#endif
    }

    // Runs the loop until stop() or a 10 s watchdog.
    static void run(EventLoop& loop)
    {
        const auto guard = loop.add_timer(std::chrono::seconds(10), [&loop] { loop.stop(); });
        loop.run();
        loop.cancel_timer(guard);
    }
};

} // namespace

TEST_F(Posix, LoopPostTimersAndFds)
{
    auto loop = make_event_loop();
    std::vector<std::string> order;
    std::thread([&] { loop->post([&] { order.push_back("posted"); }); }).join();
    const auto canceled = loop->add_timer(std::chrono::milliseconds(5), [&] { order.push_back("canceled"); });
    loop->cancel_timer(canceled);
    loop->cancel_timer(9999);
    loop->add_timer(std::chrono::milliseconds(0), [&] { order.push_back("zero"); });
    loop->add_timer(std::chrono::milliseconds(1500), [&] {
        order.push_back("timer");
        loop->stop();
    });
    int fds[2];
    ASSERT_EQ(pipe(fds), 0);
    ASSERT_TRUE(posix(*loop).watch_fd(fds[0], [&] {
        char c;
        read(fds[0], &c, 1);
        order.push_back("fd");
        posix(*loop).unwatch_fd(fds[0]);
    }));
    write(fds[1], "x", 1);
    run(*loop);
    ASSERT_EQ(order.size(), 4U);
    EXPECT_EQ(order.front(), "posted");
    EXPECT_EQ(order.back(), "timer");
    close(fds[0]);
    close(fds[1]);
}

TEST_F(Posix, LoopProcessDirectoryAndSignals)
{
    auto loop = make_event_loop();
    int events = 0;
    // The child waits for the pipe to close, so it still runs when the watch starts.
    int gate[2];
    ASSERT_EQ(pipe(gate), 0);
    const pid_t child = fork();
    if (child == 0) {
        close(gate[1]);
        char c;
        (void)!read(gate[0], &c, 1);
        _exit(0);
    }
    close(gate[0]);
    ASSERT_TRUE(posix(*loop).watch_exit(child, [&] {
        waitpid(child, nullptr, 0);
        ++events;
        write_text(dir + "/file", "x");
    }));
    close(gate[1]);
    ASSERT_TRUE(posix(*loop).watch_directory(dir, [&] {
        if (++events == 2) {
            signal_self(SIGHUP);
        }
    }));
    ASSERT_TRUE(posix(*loop).watch_signals({SIGHUP}, [&](int s) {
        EXPECT_EQ(s, SIGHUP);
        ++events;
        loop->stop();
    }));
    run(*loop);
    EXPECT_GE(events, 3);
    EXPECT_FALSE(posix(*loop).watch_directory(dir + "/missing", [] {}));
}

TEST_F(Posix, LoopKeepsEventsAfterStop)
{
    auto loop = make_event_loop();
    int fired = 0;
    for (int i = 0; i < 2; ++i) {
        loop->add_timer(std::chrono::milliseconds(1), [&] {
            ++fired;
            loop->stop();
        });
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    loop->run();
    EXPECT_EQ(fired, 1);
    loop->run(); // the second timer came with the first one
    EXPECT_EQ(fired, 2);
}

#if defined(__linux__)
TEST_F(Posix, LoopErrors)
{
    auto& api = linux_api();
    api.epoll_create1 = [](int) { return -1; };
    EXPECT_THROW(make_event_loop(), std::runtime_error);
    api = saved_linux;

    auto loop = make_event_loop();
    api.timerfd_create = [](int, int) { return -1; };
    EXPECT_THROW(loop->add_timer(std::chrono::milliseconds(1), [] {}), std::runtime_error);
    api = saved_linux;
    api.timerfd_settime = [](int, int, const itimerspec*, itimerspec*) { return -1; };
    EXPECT_THROW(loop->add_timer(std::chrono::milliseconds(1), [] {}), std::runtime_error);
    api = saved_linux;

    api.pidfd_open = [](pid_t, unsigned int) {
        errno = ENOSYS;
        return -1;
    };
    EXPECT_FALSE(posix(*loop).watch_exit(1, [] {}));
    api = saved_linux;
    api.inotify_init1 = [](int) { return -1; };
    EXPECT_FALSE(posix(*loop).watch_directory(dir, [] {}));
    api = saved_linux;
    api.pthread_sigmask = [](int, const sigset_t*, sigset_t*) { return EINVAL; };
    EXPECT_FALSE(posix(*loop).watch_signals({SIGUSR1}, [](int) {}));
    api = saved_linux;
    api.signalfd = [](int, const sigset_t*, int) { return -1; };
    EXPECT_FALSE(posix(*loop).watch_signals({SIGUSR1}, [](int) {}));
    api = saved_linux;

    api.epoll_ctl = [](int, int, int, epoll_event*) {
        errno = EBADF;
        return -1;
    };
    EXPECT_FALSE(posix(*loop).watch_fd(0, [] {}));
    const pid_t child = fork();
    if (child == 0) {
        _exit(0);
    }
    EXPECT_FALSE(posix(*loop).watch_exit(child, [] {}));
    waitpid(child, nullptr, 0);
    EXPECT_FALSE(posix(*loop).watch_directory(dir, [] {}));
    api = saved_linux;

    static int waits = 0;
    waits = 0;
    api.epoll_wait = [](int, epoll_event*, int, int) {
        errno = ++waits == 1 ? EINTR : EBADF;
        return -1;
    };
    loop->run();
    EXPECT_EQ(waits, 2);
}
#endif

TEST_F(Posix, UdpRoundTrip)
{
    auto loop = make_event_loop();
    std::vector<Datagram> got;
    auto listener = make_udp_listener(*loop, [&](const Datagram& d) {
        got.push_back(d);
        if (got.size() == 3) {
            loop->stop();
        }
    });
    const std::uint16_t port = 47011;
    ASSERT_TRUE(listener->open(port, Family::v4));
    ASSERT_TRUE(listener->open(port, Family::v4));
    ASSERT_TRUE(listener->open(port, Family::v6));
    EXPECT_TRUE(listener->is_open(port, Family::v6));
    auto sender = make_udp_sender();
    const std::vector<std::uint8_t> data(102, 0xFF);
    ASSERT_TRUE(sender->send(ipv4(127, 0, 0, 1), port, data, {}));
    ASSERT_TRUE(sender->send(*parse_ip("::1"), port, data, {}));
    ASSERT_TRUE(sender->send(ipv4(127, 0, 0, 1), port, std::vector<std::uint8_t>(3000, 1), {}));
    run(*loop);
    ASSERT_EQ(got.size(), 3U);
    std::sort(got.begin(), got.end(), [](const Datagram& a, const Datagram& b) {
        return std::make_pair(a.destination.family, a.payload.size()) <
               std::make_pair(b.destination.family, b.payload.size());
    });
    EXPECT_EQ(got[0].payload, data);
    EXPECT_EQ(got[0].destination, ipv4(127, 0, 0, 1));
    EXPECT_NE(got[0].interface_index, 0U);
    EXPECT_EQ(got[0].local_port, port);
    EXPECT_TRUE(sender->is_own_port(got[0].source_port));
    EXPECT_FALSE(sender->is_own_port(1));
    EXPECT_EQ(got[1].payload.size(), 2049U);
    EXPECT_EQ(got[2].destination.family, Family::v6);

    // Same port again is a conflict (NET-4, no SO_REUSEADDR).
    auto other = make_udp_listener(*loop, [](const Datagram&) {});
    const auto busy = other->open(port, Family::v4);
    ASSERT_FALSE(busy);
    EXPECT_EQ(busy.error().id, "err_socket");
    listener->close(port, Family::v4);
    listener->close(port, Family::v4);
    EXPECT_FALSE(listener->is_open(port, Family::v4));
}

TEST_F(Posix, UdpErrors)
{
    auto loop = make_event_loop();
    auto listener = make_udp_listener(*loop, [](const Datagram&) {});
    auto& api = posix_api();
    api.socket = [](int, int, int) { return -1; };
    EXPECT_FALSE(listener->open(47012, Family::v4));
    auto sender = make_udp_sender();
    EXPECT_FALSE(sender->send(ipv4(127, 0, 0, 1), 9, std::vector<std::uint8_t>(1), {}));
    api = saved_posix;
    api.setsockopt = [](int, int, int, const void*, socklen_t) { return -1; };
    EXPECT_FALSE(listener->open(47012, Family::v4));
    EXPECT_FALSE(listener->open(47012, Family::v6));
    EXPECT_FALSE(sender->send(ipv4(127, 0, 0, 1), 9, std::vector<std::uint8_t>(1), {}));
    api = saved_posix;
    api.getsockname = [](int, sockaddr*, socklen_t*) { return -1; };
    EXPECT_FALSE(sender->send(ipv4(127, 0, 0, 1), 9, std::vector<std::uint8_t>(1), {}));
    api = saved_posix;
    api.sendto = [](int, const void*, size_t, int, const sockaddr*, socklen_t) -> ssize_t { return -1; };
    EXPECT_FALSE(sender->send(ipv4(127, 0, 0, 1), 9, std::vector<std::uint8_t>(1), {}));
    api = saved_posix;
    // A send socket bound to an interface (SO_BINDTODEVICE / IP_BOUND_IF).
#if defined(__APPLE__)
    const char* loopback = "lo0";
#else
    const char* loopback = "lo";
#endif
    EXPECT_TRUE(sender->send(ipv4(127, 0, 0, 1), 9, std::vector<std::uint8_t>(1), loopback));
    EXPECT_FALSE(sender->send(ipv4(127, 0, 0, 1), 9, std::vector<std::uint8_t>(1), "nosuchif0"));

#if defined(__linux__)
    linux_api().epoll_ctl = [](int, int, int, epoll_event*) { return -1; };
    EXPECT_FALSE(listener->open(47014, Family::v4));
    linux_api() = saved_linux;
#endif

    // recvmsg error ends the receive loop.
    std::vector<Datagram> got;
    auto l2 = make_udp_listener(*loop, [&](const Datagram& d) { got.push_back(d); });
    ASSERT_TRUE(l2->open(47013, Family::v4));
    api.recvmsg = [](int, msghdr*, int) -> ssize_t { return -1; };
    ASSERT_TRUE(sender->send(ipv4(127, 0, 0, 1), 47013, std::vector<std::uint8_t>(1), {}));
    loop->add_timer(std::chrono::milliseconds(200), [&] { loop->stop(); });
    loop->run();
    EXPECT_TRUE(got.empty());
}

TEST_F(Posix, Resolve)
{
    const auto local = resolve_host("localhost");
    ASSERT_TRUE(local);
    EXPECT_EQ(*local, ipv4(127, 0, 0, 1));
    posix_api().getaddrinfo = [](const char*, const char*, const addrinfo*, addrinfo**) { return EAI_NONAME; };
    EXPECT_FALSE(resolve_host("x"));

    // Only IPv6 and other families in the answer.
    static sockaddr_in6 v6{};
    static sockaddr_un unix_addr{};
    static addrinfo second{};
    static addrinfo first{};
    v6.sin6_family = AF_INET6;
    v6.sin6_addr.s6_addr[15] = 1;
    unix_addr.sun_family = AF_UNIX;
    second.ai_addr = reinterpret_cast<sockaddr*>(&v6);
    first.ai_addr = reinterpret_cast<sockaddr*>(&unix_addr);
    first.ai_next = &second;
    auto& api = posix_api();
    api.getaddrinfo = [](const char*, const char*, const addrinfo*, addrinfo** out) {
        *out = &first;
        return 0;
    };
    api.freeaddrinfo = [](addrinfo*) {};
    EXPECT_EQ(*resolve_host("x"), *parse_ip("::1"));
    first.ai_next = nullptr;
    EXPECT_FALSE(resolve_host("x"));
}

TEST_F(Posix, FileStoreReadWriteAndWatch)
{
    FileStore store(dir, {}, geteuid());
    EXPECT_EQ(store.describe(), dir + "/wolngd.conf");
    EXPECT_TRUE(store.check_trust());
    EXPECT_TRUE(store.read_config()->document.sections.empty());

    const auto* general = find_section("general");
    const auto* mac = find_section("mac");
    ASSERT_TRUE(store.set_config(*general, "", *find_key(*general, "listen"), "listen", {"9", "10"}));
    ASSERT_TRUE(
        store.set_config(*mac, "02:00:00:00:00:01", *find_key(*mac, "shutdown_delay"), "shutdown_delay", {"5"}));
    ASSERT_TRUE(
        store.set_config(*mac, "02-00-00-00-00-01", *find_key(*mac, "shutdown_delay"), "shutdown_delay", {"6"}));
    std::ifstream in(store.config_path());
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    EXPECT_EQ(text, "[general]\nlisten = 9\nlisten = 10\n\n[mac 02:00:00:00:00:01]\nshutdown_delay = 6\n");

    struct stat st{};
    TargetMap targets{{"host", TargetGrant{{1}, true}}};
    ASSERT_TRUE(store.write_targets(targets));
    KeyMap keys;
    keys[1].secret = *parse_secret("MFRGGZDFMZTWQ2LK");
    ASSERT_TRUE(store.write_keys(keys));
    EXPECT_EQ(load_targets(store.read_targets()->document).targets, targets);
    EXPECT_EQ(load_keys(store.read_keys()->document).keys.at(1).secret, keys[1].secret);
    SecretMap secrets;
    secrets["api"] = Secret(std::vector<std::uint8_t>{0x61});
    ASSERT_TRUE(store.write_secrets(secrets));
    EXPECT_EQ(load_secrets(store.read_secrets()->document).secrets.at("api"), secrets["api"]);
    stat(store.secrets_path().c_str(), &st);
    EXPECT_EQ(st.st_mode & 0777, 0600U);
    stat(store.keys_path().c_str(), &st);
    EXPECT_EQ(st.st_mode & 0777, 0600U);
    EXPECT_TRUE(store.check_trust());

    auto loop = make_event_loop();
    int changes = 0;
    ASSERT_TRUE(store.watch(*loop, [&] {
        ++changes;
        loop->stop();
    }));
    loop->post([&] { (void)store.write_targets({}); });
    run(*loop);
    EXPECT_GE(changes, 1);

    // A configuration file elsewhere is watched as well.
    const std::string other = make_temp_dir();
    FileStore elsewhere(dir, other + "/x.conf", geteuid());
    EXPECT_TRUE(elsewhere.watch(*loop, [] {}));
    std::system(("rm -rf " + other).c_str());
}

TEST_F(Posix, FileStoreTrust)
{
    FileStore store(dir, {}, geteuid());
    chmod(dir.c_str(), 0770);
    EXPECT_EQ(store.check_trust().error().id, "err_not_trusted");
    chmod(dir.c_str(), 0755);
    EXPECT_TRUE(store.check_trust());
    write_text(store.config_path(), "", 0644);
    EXPECT_TRUE(store.check_trust());
    write_text(store.config_path(), "", 0664);
    EXPECT_FALSE(store.check_trust());
    write_text(store.config_path(), "", 0600);
    write_text(store.keys_path(), "", 0640);
    EXPECT_FALSE(store.check_trust());
    write_text(store.keys_path(), "", 0600);
    symlink("/etc/passwd", store.targets_path().c_str());
    EXPECT_FALSE(store.check_trust());
    unlink(store.targets_path().c_str());
    if (geteuid() == 0) {
        write_text(store.targets_path(), "", 0600);
        EXPECT_EQ(chown(store.targets_path().c_str(), 1000, 1000), 0);
        EXPECT_FALSE(store.check_trust());
    }
    posix_api().lstat = [](const char*, struct stat*) {
        errno = EACCES;
        return -1;
    };
    EXPECT_EQ(store.check_trust().error().id, "err_file");
}

TEST_F(Posix, FileErrors)
{
    auto& api = posix_api();
    FileStore store(dir + "/sub", {}, geteuid());
    api.mkdir = [](const char*, mode_t) {
        errno = EACCES;
        return -1;
    };
    EXPECT_FALSE(store.write_targets({}));
    EXPECT_FALSE(store.write_keys({}));
    EXPECT_FALSE(store.write_secrets({}));
    EXPECT_FALSE(store.set_config(config_schema()[0], "", config_schema()[0].keys[0], "listen", {"9"}));
    auto loop = make_event_loop();
    EXPECT_FALSE(store.watch(*loop, [] {}));
    EXPECT_FALSE(write_private_file(dir + "/a/b.conf", "x"));
    api = saved_posix;

    const auto file = dir + "/f";
    write_text(file, "abc");
    api.open = failing_open;
    EXPECT_FALSE(read_text_file(file));
    EXPECT_FALSE(write_file_atomic(file, "x", 0600));
    EXPECT_FALSE(read_private_file(file));
    EXPECT_FALSE(store.read_config());
    EXPECT_FALSE(store.read_secrets());
    EXPECT_FALSE(store.write_secrets({}));
    EXPECT_FALSE(store.set_config(config_schema()[0], "", config_schema()[0].keys[0], "listen", {"9"}));
    api = saved_posix;
    api.read = [](int, void*, size_t) -> ssize_t { return -1; };
    EXPECT_FALSE(read_text_file(file));
    api = saved_posix;
    api.write = [](int, const void*, size_t) -> ssize_t { return -1; };
    EXPECT_FALSE(write_file_atomic(file, "x", 0600));
    api = saved_posix;
    api.fsync = [](int) { return -1; };
    EXPECT_FALSE(write_file_atomic(file, "x", 0600));
    api = saved_posix;
    api.rename = [](const char*, const char*) { return -1; };
    EXPECT_FALSE(write_file_atomic(file, "x", 0600));
    api = saved_posix;
    ASSERT_TRUE(write_file_atomic(file, "", 0600));
    EXPECT_EQ(*read_text_file(file), "");
}

TEST_F(Posix, PrivateFile)
{
    const auto path = dir + "/cfg/wolng/wolng.conf";
    EXPECT_EQ(*read_private_file(path), "");
    ASSERT_TRUE(write_private_file(path, "[general]\n"));
    EXPECT_EQ(*read_private_file(path), "[general]\n");
    chmod(path.c_str(), 0644);
    const auto insecure = read_private_file(path);
    ASSERT_FALSE(insecure);
    EXPECT_EQ(insecure.error().id, "err_insecure_file");
    EXPECT_NE(insecure.error().args[1].find("chmod 600"), std::string::npos);
}

TEST_F(Posix, ConsoleHelpers)
{
    char a0[] = "prog";
    char a1[] = "x";
    char* argv[] = {a0, a1};
    EXPECT_EQ(command_line_args(2, argv), (std::vector<std::string>{"x"}));
    init_console();
    setenv("HOME", "/home/u", 1);
    unsetenv("XDG_CONFIG_HOME");
#if defined(__APPLE__)
    EXPECT_EQ(default_sender_config(), "/home/u/Library/Application Support/WOLng/wolng.conf");
#else
    EXPECT_EQ(default_sender_config(), "/home/u/.config/wolng/wolng.conf");
    setenv("XDG_CONFIG_HOME", "/xdg", 1);
    EXPECT_EQ(default_sender_config(), "/xdg/wolng/wolng.conf");
    setenv("XDG_CONFIG_HOME", "relative", 1);
    EXPECT_EQ(default_sender_config(), "/home/u/.config/wolng/wolng.conf");
    unsetenv("XDG_CONFIG_HOME");
    unsetenv("HOME");
    EXPECT_EQ(default_sender_config(), "./.config/wolng/wolng.conf");
#endif
}

TEST_F(Posix, AdminAndHostName)
{
    EXPECT_EQ(is_admin(), geteuid() == 0);
    EXPECT_FALSE(host_name().empty());
    posix_api().geteuid = [] { return static_cast<uid_t>(1000); };
    EXPECT_FALSE(is_admin());
    posix_api().gethostname = [](char*, size_t) { return -1; };
    EXPECT_EQ(host_name(), "localhost");
}

TEST_F(Posix, ProcessRunner)
{
    auto loop = make_event_loop();
    auto runner = make_process_runner(*loop);
    std::vector<ProcessResult> results;
    const auto collect = [&](ProcessResult r) {
        results.push_back(std::move(r));
        if (results.size() == 5) {
            loop->stop();
        }
    };
    runner->run_env({"sh", "-c", "echo $WOLNG_GREETING"}, {"WOLNG_GREETING=hi"}, std::chrono::seconds(10), collect);
    runner->run({"sh", "-c", "echo oops >&2; exit 3"}, std::chrono::seconds(10), collect);
    runner->run({"/nonexistent/program"}, std::chrono::seconds(10), collect);
    runner->run({"sh", "-c", "head -c 100000 /dev/zero"}, std::chrono::seconds(10), collect);
    runner->run({"sleep", "10"}, std::chrono::seconds(1), collect);
    run(*loop);
    ASSERT_EQ(results.size(), 5U);
    std::map<std::string, ProcessResult> by_kind;
    for (auto& r : results) {
        if (r.start_error) {
            by_kind["error"] = r;
        } else if (r.timed_out) {
            by_kind["timeout"] = r;
        } else if (r.exit_code == 3) {
            by_kind["exit3"] = r;
        } else if (r.out.size() > 100) {
            by_kind["big"] = r;
        } else {
            by_kind["echo"] = r;
        }
    }
    EXPECT_EQ(by_kind["echo"].out, "hi\n");
    EXPECT_EQ(by_kind["exit3"].err, "oops\n");
    EXPECT_EQ(by_kind["big"].out.size(), 64U * 1024U);
    EXPECT_EQ(by_kind["timeout"].exit_code, 128 + SIGTERM);
    EXPECT_EQ(by_kind["error"].start_error->id, "err_process_start");
}

TEST_F(Posix, ProcessRunnerKillAndFailures)
{
    auto loop = make_event_loop();
    auto runner = make_process_runner(*loop);
    std::optional<ProcessResult> result;
    runner->run({"sh", "-c", "trap '' TERM; sleep 30"}, std::chrono::seconds(1), [&](ProcessResult r) {
        result = std::move(r);
        loop->stop();
    });
    run(*loop);
    ASSERT_TRUE(result);
    EXPECT_TRUE(result->timed_out);
    EXPECT_EQ(result->exit_code, 128 + SIGKILL);

    posix_api().pipe = [](int*) {
        errno = EMFILE;
        return -1;
    };
    result.reset();
    runner->run({"/bin/true"}, std::chrono::seconds(1), [&](ProcessResult r) { result = std::move(r); });
    loop->post([&] { loop->stop(); });
    run(*loop);
    ASSERT_TRUE(result);
    EXPECT_TRUE(result->start_error);
    posix_api() = saved_posix;

#if defined(__linux__)
    // Without an exit watch the child is reaped by waiting.
    linux_api().pidfd_open = [](pid_t, unsigned int) { return -1; };
    result.reset();
    runner->run({"/bin/true"}, std::chrono::seconds(5), [&](ProcessResult r) { result = std::move(r); });
    ASSERT_TRUE(result);
    EXPECT_EQ(result->exit_code, 0);
#endif
}

TEST_F(Posix, RunAs)
{
    auto loop = make_event_loop();
    auto runner = make_process_runner(*loop);
    const auto start_as = [&](const std::string& user, const std::vector<std::string>& argv) {
        std::optional<ProcessResult> result;
        runner->run_as(user, argv, std::chrono::seconds(10), [&](ProcessResult r) {
            result = std::move(r);
            loop->stop();
        });
        run(*loop);
        return *result;
    };
    const std::string self = getpwuid(geteuid())->pw_name;
    if (geteuid() == 0) {
        const auto* nobody = getpwnam("nobody");
        const auto id = start_as("nobody", {"id", "-u"});
        EXPECT_EQ(id.exit_code, 0);
        EXPECT_EQ(std::string(trim(id.out)), std::to_string(nobody->pw_uid));
        EXPECT_EQ(std::string(trim(start_as("nobody", {"/bin/sh", "-c", "echo $HOME"}).out)), nobody->pw_dir);
        EXPECT_EQ(start_as("nobody", {"/nonexistent/x"}).start_error->id, "err_process_start");
    } else {
        EXPECT_TRUE(start_as(self, {"id"}).start_error); // setgroups needs root
        // The forked child inherits the replaced functions, so the switch to the own user succeeds.
        posix_api().setgroups = [](auto, const gid_t*) { return 0; };
        posix_api().setgid = [](gid_t) { return 0; };
        posix_api().setuid = [](uid_t) { return 0; };
        const auto id = start_as(self, {"id", "-u"});
        EXPECT_EQ(id.exit_code, 0);
        EXPECT_EQ(std::string(trim(id.out)), std::to_string(geteuid()));
        posix_api() = saved_posix;
    }
    EXPECT_EQ(start_as("no-such-user-x", {"id"}).start_error->id, "err_unknown_user");
    EXPECT_EQ(start_as(self, {"no-such-program-x"}).start_error->id, "err_process_start");
    const std::string path = std::getenv("PATH");
    unsetenv("PATH");
    EXPECT_TRUE(start_as(self, {"no-such-program-x"}).start_error);
    setenv("PATH", ":/nonexistent", 1);
    EXPECT_TRUE(start_as(self, {"no-such-program-x"}).start_error);
    setenv("PATH", path.c_str(), 1);

    posix_api().getgrouplist = [](const char*, auto, auto*, int*) { return -1; };
    EXPECT_EQ(start_as(self, {"id"}).start_error->id, "err_unknown_user");
    posix_api() = saved_posix;
    posix_api().open = failing_open;
    EXPECT_EQ(start_as(self, {"/bin/true"}).start_error->id, "err_process_start");
    posix_api() = saved_posix;
    static int pipes = 0;
    pipes = 0;
    posix_api().pipe = [](int* fds) {
        if (++pipes == 3) {
            errno = EMFILE;
            return -1;
        }
        return ::pipe(fds);
    };
    EXPECT_TRUE(start_as(self, {"/bin/true"}).start_error);
    posix_api() = saved_posix;
    posix_api().fork = [] {
        errno = EAGAIN;
        return pid_t{-1};
    };
    EXPECT_TRUE(start_as(self, {"/bin/true"}).start_error);

    // The child side, run in this process with fakes.
    static int exits = 0;
    exits = 0;
    posix_api().fork = [] { return pid_t{0}; };
    posix_api()._exit = [](int) { ++exits; };
    posix_api().signal = [](int, void (*)(int)) -> void (*)(int) { return SIG_DFL; };
    posix_api().sigprocmask = [](int, const sigset_t*, sigset_t*) { return 0; };
    posix_api().waitpid = [](pid_t, int*, int) { return pid_t{-1}; };
    posix_api().dup2 = [](int, int) {
        errno = EBADF;
        return -1;
    };
    EXPECT_EQ(start_as(self, {"/bin/true"}).start_error->args[1], errno_text(EBADF));
    posix_api().dup2 = [](int, int) { return 0; };
    posix_api().setgroups = [](auto, const gid_t*) { return 0; };
    posix_api().setgid = [](gid_t) { return 0; };
    posix_api().setuid = [](uid_t) { return 0; };
    posix_api().execve = [](const char*, char* const*, char* const*) {
        errno = ENOEXEC;
        return -1;
    };
    EXPECT_EQ(start_as(self, {"/bin/true"}).start_error->args[1], errno_text(ENOEXEC));
    EXPECT_EQ(exits, 2);
}

TEST_F(Posix, HostHelpers)
{
    EXPECT_EQ(shutdown_when(0), "now");
    EXPECT_EQ(shutdown_when(1), "+1");
    EXPECT_EQ(shutdown_when(60), "+1");
    EXPECT_EQ(shutdown_when(61), "+2");
    ProcessResult r;
    r.exit_code = 0;
    EXPECT_TRUE(process_status("p", r));
    r.exit_code = 1;
    r.out = " out ";
    EXPECT_EQ(process_status("p", r).error(), make_error("err_process_exit", {"p", "1", "out"}));
    r.err = "err";
    EXPECT_EQ(process_status("p", r).error().args[2], "err");
    r.timed_out = true;
    EXPECT_EQ(process_status("p", r).error().id, "err_process_timeout");
    r.start_error = make_error("err_process_start", {"p", "x"});
    EXPECT_EQ(process_status("p", r).error().id, "err_process_start");
}

TEST_F(Posix, LinuxHostControl)
{
    const auto script = dir + "/shutdown";
    const auto log_file = dir + "/calls";
    write_text(script,
               "#!/bin/sh\necho \"$@\" >> " + log_file +
                   "\n[ \"$1\" = \"-c\" ] && exit 0\n[ \"$3\" = fail ] && exit 1\nexit 0\n",
               0700);
    const auto marker = dir + "/scheduled";
    auto loop = make_event_loop();
    auto runner = make_process_runner(*loop);
    LinuxHostControl host(*runner, *loop, script, marker);
    std::vector<std::string> results;
    host.schedule(Action::shutdown, 90, "bye", [&](Status st) { results.push_back(st ? "ok" : "fail"); });
    host.schedule(Action::restart, 0, "fail", [&](Status st) { results.push_back(st ? "ok" : "fail"); });
    host.cancel([&](Expected<bool> r) { results.push_back(*r ? "canceled" : "none"); });
    loop->add_timer(std::chrono::milliseconds(1500), [&] {
        write_text(marker, "x");
        host.cancel([&](Expected<bool> r) {
            results.push_back(*r ? "canceled" : "none");
            write_text(script, "#!/bin/sh\nexit 2\n", 0700);
            host.cancel([&](Expected<bool> r2) {
                results.push_back(r2 ? "?" : "error");
                loop->stop();
            });
        });
    });
    run(*loop);
    std::sort(results.begin(), results.end());
    EXPECT_EQ(results, (std::vector<std::string>{"canceled", "error", "fail", "none", "ok"}));
    std::ifstream in(log_file);
    const std::string calls((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    EXPECT_NE(calls.find("-h +2 bye"), std::string::npos);
    EXPECT_NE(calls.find("-r now fail"), std::string::npos);
    EXPECT_NE(calls.find("-c"), std::string::npos);
}

TEST_F(Posix, LoggingHostControl)
{
    FakeLoop loop;
    CaptureSink sink;
    Logger log(sink, Level::debug);
    LoggingHostControl host(loop, log);
    std::vector<std::string> r;
    host.cancel([&](Expected<bool> x) { r.push_back(*x ? "y" : "n"); });
    host.schedule(Action::shutdown, 5, "m", [&](Status st) { r.push_back(st ? "ok" : "x"); });
    host.cancel([&](Expected<bool> x) { r.push_back(*x ? "y" : "n"); });
    host.schedule(Action::restart, 0, "m", [&](Status) {});
    host.cancel([&](Expected<bool> x) { r.push_back(*x ? "y" : "n"); });
    loop.run_posted();
    EXPECT_EQ(r, (std::vector<std::string>{"n", "ok", "y", "n"}));
    EXPECT_EQ(sink.events[1].fields[0].value, "host_shutdown");
}

TEST_F(Posix, SockaddrHelpers)
{
    sockaddr_un u{};
    u.sun_family = AF_UNIX;
    IpAddress ip;
    std::uint16_t port = 0;
    EXPECT_FALSE(from_sockaddr(reinterpret_cast<sockaddr*>(&u), ip, port));
    const auto a = to_sockaddr(*parse_ip("::1"), 9);
    ASSERT_TRUE(from_sockaddr(a.get(), ip, port));
    EXPECT_EQ(port, 9);
    alignas(cmsghdr) char buffer[CMSG_SPACE(sizeof(int))] = {};
    auto* c = reinterpret_cast<cmsghdr*>(buffer);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    Datagram d;
    read_packet_info(*c, d);
    EXPECT_EQ(d.interface_index, 0U);
}

TEST_F(Posix, NetworkMonitor)
{
    auto monitor = make_network_monitor();
    const auto list = monitor->interfaces();
    ASSERT_TRUE(list);
    const auto lo = std::find_if(list->begin(), list->end(), [](const NetInterface& n) { return n.loopback; });
    ASSERT_NE(lo, list->end());
    EXPECT_NE(lo->index, 0U);
    ASSERT_FALSE(lo->addresses.empty());
    EXPECT_EQ(lo->addresses[0].prefix, 8);

    auto loop = make_event_loop();
    // The route socket is replaced by a pipe to trigger a change.
    static int fds[2];
    ASSERT_EQ(pipe(fds), 0);
    fcntl(fds[0], F_SETFL, O_NONBLOCK);
    auto& api = posix_api();
    api.socket = [](int, int, int) { return fds[0]; };
    api.bind = [](int, const sockaddr*, socklen_t) { return 0; };
    int changes = 0;
    ASSERT_TRUE(monitor->start(*loop, [&] {
        ++changes;
        loop->stop();
    }));
    api = saved_posix;
    write(fds[1], "x", 1);
    run(*loop);
    EXPECT_EQ(changes, 1);
    monitor->stop();
    monitor->stop();
    close(fds[1]);

    api.socket = [](int, int, int) { return -1; };
    EXPECT_FALSE(monitor->start(*loop, [] {}));
    api = saved_posix;
#if defined(__linux__)
    // Netlink only: the macOS route socket is not bound.
    api.bind = [](int, const sockaddr*, socklen_t) { return -1; };
    EXPECT_FALSE(monitor->start(*loop, [] {}));
    api = saved_posix;
#endif
    api.getifaddrs = [](ifaddrs**) { return -1; };
    EXPECT_FALSE(monitor->interfaces());
}

TEST_F(Posix, SystemGlue)
{
#if defined(__linux__)
    // sd_notify to a test socket, abstract and path based.
    const auto path = dir + "/notify";
    const int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strcpy(addr.sun_path, path.c_str());
    ASSERT_EQ(bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr), 0);
    setenv("NOTIFY_SOCKET", path.c_str(), 1);
    int rc = run_service([](ServiceHost& host) {
        host.set_stop_handler([] {});
        host.ready();
        host.stopping();
        return 4;
    });
    EXPECT_EQ(rc, 4);
    char buffer[64] = {};
    EXPECT_EQ(recv(fd, buffer, sizeof buffer, 0), 7);
    EXPECT_STREQ(buffer, "READY=1");
    close(fd);
    setenv("NOTIFY_SOCKET", "@wolng-test-notify", 1);
    run_service([](ServiceHost& host) {
        host.ready();
        return 0;
    });
    setenv("NOTIFY_SOCKET", std::string(200, 'x').c_str(), 1);
    run_service([](ServiceHost& host) {
        host.ready();
        return 0;
    });
    unsetenv("NOTIFY_SOCKET");
    run_service([](ServiceHost& host) {
        host.ready();
        return 0;
    });
    setenv("NOTIFY_SOCKET", path.c_str(), 1);
    posix_api().socket = [](int, int, int) { return -1; };
    run_service([](ServiceHost& host) {
        host.ready();
        return 0;
    });
    posix_api() = saved_posix;
    unsetenv("NOTIFY_SOCKET");
#else
    // launchd: no readiness protocol.
    const int rc = run_service([](ServiceHost& host) {
        host.set_stop_handler([] {});
        host.ready();
        host.stopping();
        return 4;
    });
    EXPECT_EQ(rc, 4);
#endif

    ::testing::internal::CaptureStderr();
    make_service_sink()->write(Event{"started", Level::warn, {{"a", "b"}}});
    make_console_sink()->write(Event{"stopped", Level::info, {}});
    const auto text = ::testing::internal::GetCapturedStderr();
#if defined(__linux__)
    EXPECT_NE(text.find("<4>started a=b\n"), std::string::npos);
#endif
    EXPECT_NE(text.find(" info stopped\n"), std::string::npos);

    EXPECT_FALSE(make_translator()->lookup("err_usage"));
#if defined(__linux__)
    // German catalog compiled from l10n/de-DE.po (needs msgfmt and the de_DE.UTF-8 locale).
    std::filesystem::create_directories(dir + "/de/LC_MESSAGES");
    ASSERT_EQ(std::system(("msgfmt -o " + dir + "/de/LC_MESSAGES/wolng.mo " WOLNG_SOURCE_DIR "/l10n/de-DE.po").c_str()),
              0);
    setenv("LC_ALL", "de_DE.UTF-8", 1);
    const auto german = make_gettext_translator(dir);
    unsetenv("LC_ALL");
    EXPECT_EQ(german->lookup("err_key_missing"), "Schl\u00fcssel {1} gibt es nicht.");
    EXPECT_FALSE(german->lookup("no_such_id"));
    std::setlocale(LC_ALL, "C");
#elif defined(__APPLE__)
    // A bundle laid out like the installed one, with an English catalog.
    const auto bundle = dir + "/WOLng.bundle";
    std::filesystem::create_directories(bundle + "/Contents/Resources/en.lproj");
    std::filesystem::copy_file(WOLNG_SOURCE_DIR "/packaging/macos/Info.plist", bundle + "/Contents/Info.plist");
    write_text(bundle + "/Contents/Resources/en.lproj/Localizable.strings", "\"err_usage\" = \"Usage!\";\n");
    setenv("WOLNG_TEST_BUNDLE", bundle.c_str(), 1);
    const auto english = make_translator();
    unsetenv("WOLNG_TEST_BUNDLE");
    EXPECT_EQ(english->lookup("err_usage"), "Usage!");
    EXPECT_FALSE(english->lookup("no_such_id"));
#endif

    setenv("WOLNG_TEST_ROOT", dir.c_str(), 1);
    EXPECT_EQ(make_service_store()->describe(), dir + "/wolngd.conf");
    unsetenv("WOLNG_TEST_ROOT");
#if defined(__linux__)
    EXPECT_EQ(make_service_store("/x.conf")->describe(), "/x.conf");
#elif defined(__APPLE__)
    EXPECT_EQ(make_service_store()->describe(), "/Library/Application Support/WOLng/wolngd.conf");
#endif

    auto loop = make_event_loop();
    auto runner = make_process_runner(*loop);
    CaptureSink sink;
    Logger log(sink);
    EXPECT_NE(make_host_control(*loop, *runner, log), nullptr);

    std::vector<std::string> got;
    ASSERT_TRUE(install_stop_handlers(
        *loop,
        [&] {
            got.push_back("stop");
            loop->stop();
        },
        [&] { got.push_back("reload"); }));
    signal_self(SIGHUP);
    signal_self(SIGTERM);
    run(*loop);
    EXPECT_EQ(got, (std::vector<std::string>{"reload", "stop"}));
}

TEST_F(Posix, ClockAndWipe)
{
    std::istringstream in("abc\n");
    auto* old = std::cin.rdbuf(in.rdbuf());
    EXPECT_EQ(read_all_stdin(), "abc\n");
    std::cin.rdbuf(old);
    sleep_until_unix(0);
    EXPECT_GT(system_clock().unix_time(), 1700000000);
    const auto a = system_clock().steady();
    EXPECT_GE(system_clock().steady(), a);
    IniDocument doc;
    doc.add_section("key", "1").entries.push_back({"secret", "ABC", {}});
    wipe(doc);
    EXPECT_TRUE(doc.sections[0].entries[0].value.empty());
}

TEST_F(Posix, ChildSignalsReset)
{
    // The services ignore (kqueue) or block (signalfd) SIGTERM; children must get it back.
    const auto old_handler = ::signal(SIGTERM, SIG_IGN);
    sigset_t term;
    sigemptyset(&term);
    sigaddset(&term, SIGTERM);
    sigset_t old_mask;
    pthread_sigmask(SIG_BLOCK, &term, &old_mask);
    auto loop = make_event_loop();
    auto runner = make_process_runner(*loop);
    std::optional<ProcessResult> result;
    runner->run({"/bin/sh", "-c", "kill -TERM $$; echo alive"}, std::chrono::seconds(10), [&](ProcessResult r) {
        result = std::move(r);
        loop->stop();
    });
    run(*loop);
    pthread_sigmask(SIG_SETMASK, &old_mask, nullptr);
    ::signal(SIGTERM, old_handler);
    ASSERT_TRUE(result);
    EXPECT_EQ(result->exit_code, 128 + SIGTERM);
    EXPECT_EQ(result->out, "");
}

#if defined(__APPLE__)
TEST_F(Posix, MacHostControl)
{
    const auto script = dir + "/shutdown";
    const auto log_file = dir + "/calls";
    write_text(script, "#!/bin/sh\necho \"$@\" >> " + log_file + "\n[ \"$3\" = fail ] && exit 1\nexit 0\n", 0700);
    // A waiting shutdown(8), found by its path through faked process listings.
    static pid_t waiting = -1;
    static bool listed = true;
    static std::string program;
    program = script;
    listed = true;
    waiting = fork();
    if (waiting == 0) {
        // Earlier tests left SIGTERM ignored in this process.
        ::signal(SIGTERM, SIG_DFL);
        pause();
        _exit(0);
    }
    mac_api().proc_listallpids = [](void* buffer, int) {
        auto* pids = static_cast<int*>(buffer);
        pids[0] = 0;
        pids[1] = 1;
        pids[2] = waiting;
        return listed ? 3 : 2;
    };
    mac_api().proc_pidpath = [](int pid, void* buffer, uint32_t size) {
        const std::string path = pid == waiting ? program : "/sbin/launchd";
        std::snprintf(static_cast<char*>(buffer), size, "%s", path.c_str());
        return static_cast<int>(path.size());
    };

    auto loop = make_event_loop();
    auto runner = make_process_runner(*loop);
    MacHostControl host(*runner, *loop, script);
    std::vector<std::string> results;
    const auto add = [&](std::string r) {
        results.push_back(std::move(r));
        if (results.size() == 4) {
            loop->stop();
        }
    };
    host.schedule(Action::shutdown, 90, "bye", [&](Status st) { add(st ? "ok" : "fail"); });
    host.schedule(Action::restart, 0, "fail", [&](Status st) { add(st ? "ok" : "fail"); });
    host.cancel([&](Expected<bool> r) { add(*r ? "canceled" : "?"); });
    listed = false;
    host.cancel([&](Expected<bool> r) { add(*r ? "?" : "none"); });
    run(*loop);

    int status = 0;
    pid_t reaped = 0;
    for (int i = 0; i < 250 && (reaped = waitpid(waiting, &status, WNOHANG)) == 0; ++i) {
        usleep(20000);
    }
    if (reaped == 0) {
        kill(waiting, SIGKILL);
        waitpid(waiting, &status, 0);
    }
    EXPECT_EQ(reaped, waiting);
    EXPECT_TRUE(WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM);
    std::sort(results.begin(), results.end());
    EXPECT_EQ(results, (std::vector<std::string>{"canceled", "fail", "none", "ok"}));
    std::ifstream in(log_file);
    const std::string calls((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    EXPECT_NE(calls.find("-h +2 bye"), std::string::npos);
    EXPECT_NE(calls.find("-r now fail"), std::string::npos);
}

TEST_F(Posix, MacLoopErrors)
{
    auto& api = mac_api();
    api.kqueue = [] { return -1; };
    EXPECT_THROW((void)make_event_loop(), std::runtime_error);
    api = saved_mac;
    api.kevent = [](int, const struct kevent*, int, struct kevent*, int, const struct timespec*) {
        errno = EBADF;
        return -1;
    };
    EXPECT_THROW((void)make_event_loop(), std::runtime_error);
    api = saved_mac;

    auto loop = make_event_loop();
    posix(*loop).unwatch_fd(12345);
    api.kevent = [](int, const struct kevent*, int, struct kevent*, int, const struct timespec*) {
        errno = EBADF;
        return -1;
    };
    EXPECT_THROW(loop->add_timer(std::chrono::seconds(1), [] {}), std::runtime_error);
    EXPECT_FALSE(posix(*loop).watch_directory(dir, [] {}));
    EXPECT_FALSE(posix(*loop).watch_signals({SIGUSR2}, [](int) {}));

    // Waiting: interrupted once, then failed.
    static int waits = 0;
    waits = 0;
    api.kevent = [](int, const struct kevent*, int, struct kevent*, int events, const struct timespec*) {
        if (events == 0) {
            return 0;
        }
        errno = ++waits == 1 ? EINTR : EBADF;
        return -1;
    };
    loop->run();
    EXPECT_EQ(waits, 2);
    api = saved_mac;
}

TEST_F(Posix, MacInterfacesAndBinding)
{
    static ifaddrs entry{};
    entry.ifa_name = const_cast<char*>("fake0");
    posix_api().getifaddrs = [](ifaddrs** out) {
        *out = &entry;
        return 0;
    };
    posix_api().freeifaddrs = [](ifaddrs*) {};
    const auto list = make_network_monitor()->interfaces();
    ASSERT_TRUE(list);
    ASSERT_EQ(list->size(), 1U);
    EXPECT_EQ((*list)[0].name, "fake0");
    EXPECT_TRUE((*list)[0].addresses.empty());
    posix_api() = saved_posix;

    const int fd = socket(AF_INET6, SOCK_DGRAM, 0);
    ASSERT_GE(fd, 0);
    EXPECT_EQ(bind_to_interface(fd, Family::v6, "lo0"), 0);
    EXPECT_EQ(bind_to_interface(fd, Family::v6, "nosuchif0"), -1);
    close(fd);
}
#endif

TEST_F(Posix, ModuleLoader)
{
    const std::filesystem::path module(WOLNG_TEST_MODULE);
    const auto build = module.parent_path().string();
    const auto suffix = module.extension().string();
    PosixModuleLoader loader(build, geteuid(), "libwolng-", suffix);
    EXPECT_EQ(loader.directory(), build);
    const auto files = loader.files();
    ASSERT_TRUE(files);
    EXPECT_EQ(*files, (std::vector<std::string>{std::string(WOLNG_TEST_MODULE_NOENTRY), module.string()}));

    const auto entry = loader.load(module.string());
    ASSERT_TRUE(entry);
    const auto* e = reinterpret_cast<const ModuleEntry* (*)()>(*entry)();
    EXPECT_STREQ(e->name, "test");
    FakeModuleHost host;
    EXPECT_EQ(e->create(host)->name(), "test");
    EXPECT_EQ(loader.load(WOLNG_TEST_MODULE_NOENTRY).error().id, "err_module_entry");
    EXPECT_EQ(loader.load(build + "/none.so").error().id, "err_module_load");

    EXPECT_TRUE(loader.check_trust(dir + "/none"));
    EXPECT_TRUE(loader.check_trust(dir));
    chmod(dir.c_str(), 0775);
    EXPECT_EQ(loader.check_trust(dir).error().id, "err_not_trusted");
    chmod(dir.c_str(), 0755);
    symlink(dir.c_str(), (dir + "/link").c_str());
    EXPECT_FALSE(loader.check_trust(dir + "/link"));
    PosixModuleLoader missing(dir + "/none", 0, "libwolng-", suffix);
    ASSERT_TRUE(missing.files());
    EXPECT_TRUE(missing.files()->empty());

    auto& api = posix_api();
    api.lstat = [](const char*, struct stat* st) {
        *st = {};
        st->st_mode = S_IFDIR | 0755;
        st->st_uid = 4321;
        return 0;
    };
    EXPECT_EQ(PosixModuleLoader(dir, 1234, "", "").check_trust(dir).error().id, "err_not_trusted");
    api.lstat = [](const char*, struct stat*) {
        errno = EACCES;
        return -1;
    };
    EXPECT_EQ(loader.check_trust(dir).error().id, "err_file");
    api.opendir = [](const char*) -> DIR* {
        errno = EACCES;
        return nullptr;
    };
    EXPECT_EQ(loader.files().error().id, "err_file");
    api.dlopen = [](const char*, int) -> void* { return nullptr; };
    EXPECT_EQ(loader.load(module.string()).error().id, "err_module_load");
    api = saved_posix;

    setenv("WOLNG_TEST_MODULE_DIR", build.c_str(), 1);
    EXPECT_EQ(make_module_loader()->directory(), build);
    unsetenv("WOLNG_TEST_MODULE_DIR");
    EXPECT_TRUE(make_module_loader()->directory().ends_with("/lib/wolng/modules"));
}

#endif
