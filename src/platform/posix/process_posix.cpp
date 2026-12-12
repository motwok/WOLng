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

#include "platform/posix/process_posix.hpp"
#include "platform/posix/api.hpp"
#include "platform/posix/loop.hpp"

#include "core/text.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <memory>

extern char** environ;

namespace wolng {

namespace {

constexpr std::size_t max_output = 64 * 1024;

struct Child {
    int pid = -1;
    int out = -1;
    int err = -1;
    ProcessResult result;
    EventLoop::TimerId timeout_timer = 0;
    EventLoop::TimerId kill_timer = 0;
    std::function<void(ProcessResult)> done;
};

void drain(int fd, std::string& into)
{
    char buffer[4096];
    for (;;) {
        const auto n = posix_api().read(fd, buffer, sizeof buffer);
        if (n <= 0) {
            return;
        }
        const auto room = max_output - std::min(max_output, into.size());
        into.append(buffer, std::min(room, static_cast<std::size_t>(n)));
    }
}

void close_all(std::initializer_list<int> fds)
{
    for (int fd : fds) {
        if (fd >= 0) {
            posix_api().close(fd);
        }
    }
}

#if defined(__APPLE__)
using group_id = int;
#else
using group_id = gid_t;
#endif

class PosixProcessRunner final : public ProcessRunner {
public:
    explicit PosixProcessRunner(PosixLoop& loop) : loop_(loop) {}

    void run(const std::vector<std::string>& argv, std::chrono::seconds timeout,
             std::function<void(ProcessResult)> done) override
    {
        start({}, argv, {}, timeout, std::move(done));
    }

    void run_env(const std::vector<std::string>& argv, const std::vector<std::string>& env,
                 std::chrono::seconds timeout, std::function<void(ProcessResult)> done) override
    {
        start({}, argv, env, timeout, std::move(done));
    }

    void run_as(const std::string& user, const std::vector<std::string>& argv, std::chrono::seconds timeout,
                std::function<void(ProcessResult)> done) override
    {
        start(user, argv, {}, timeout, std::move(done));
    }

private:
    void start(const std::string& user, const std::vector<std::string>& argv, const std::vector<std::string>& env,
               std::chrono::seconds timeout, std::function<void(ProcessResult)> done)
    {
        auto& api = posix_api();
        int out[2] = {-1, -1};
        int err[2] = {-1, -1};
        if (api.pipe(out) != 0 || api.pipe(err) != 0) {
            const int error = errno;
            close_all({out[0], out[1], err[0], err[1]});
            fail(make_error("err_process_start", {argv[0], errno_text(error)}), std::move(done));
            return;
        }
        for (int fd : {out[0], out[1], err[0], err[1]}) {
            api.fcntl(fd, F_SETFD, FD_CLOEXEC);
        }
        for (int fd : {out[0], err[0]}) {
            api.fcntl(fd, F_SETFL, O_NONBLOCK);
        }
        auto pid = user.empty() ? spawn(argv, env, out[1], err[1]) : fork_as(user, argv, out[1], err[1]);
        close_all({out[1], err[1]});
        if (!pid) {
            close_all({out[0], err[0]});
            fail(pid.error(), std::move(done));
            return;
        }
        auto child = std::make_shared<Child>();
        child->pid = *pid;
        child->out = out[0];
        child->err = err[0];
        child->done = std::move(done);
        // Without a watch the output is still read when the child ends.
        (void)loop_.watch_fd(child->out, [child] { drain(child->out, child->result.out); });
        (void)loop_.watch_fd(child->err, [child] { drain(child->err, child->result.err); });
        child->timeout_timer = loop_.add_timer(timeout, [this, child] {
            child->timeout_timer = 0;
            child->result.timed_out = true;
            posix_api().kill(child->pid, SIGTERM);
            child->kill_timer = loop_.add_timer(std::chrono::seconds(5), [child] {
                child->kill_timer = 0;
                posix_api().kill(child->pid, SIGKILL);
            });
        });
        const auto st = loop_.watch_exit(child->pid, [this, child] { finish(child); });
        if (!st) {
            // Without an exit notification the child is reaped by waiting here.
            finish(child);
        }
    }

    static Expected<int> spawn(const std::vector<std::string>& argv, const std::vector<std::string>& env, int out,
                               int err)
    {
        auto& api = posix_api();
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
        posix_spawn_file_actions_adddup2(&actions, out, 1);
        posix_spawn_file_actions_adddup2(&actions, err, 2);
        std::vector<char*> args;
        for (const auto& a : argv) {
            args.push_back(const_cast<char*>(a.c_str()));
        }
        args.push_back(nullptr);
        std::vector<std::string> merged;
        std::vector<char*> envp;
        if (!env.empty()) {
            std::vector<std::string> current;
            for (char** e = environ; *e != nullptr; ++e) {
                current.emplace_back(*e);
            }
            merged = merge_environment(current, env);
            for (auto& e : merged) {
                envp.push_back(e.data());
            }
            envp.push_back(nullptr);
        }
        // The service ignores or blocks its stop signals; a child must not inherit that.
        posix_spawnattr_t attr;
        posix_spawnattr_init(&attr);
        sigset_t defaults;
        sigfillset(&defaults);
        sigdelset(&defaults, SIGKILL);
        sigdelset(&defaults, SIGSTOP);
        posix_spawnattr_setsigdefault(&attr, &defaults);
        sigset_t none;
        sigemptyset(&none);
        posix_spawnattr_setsigmask(&attr, &none);
        posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK);
        pid_t pid = -1;
        const auto fn = argv[0].find('/') == std::string::npos ? api.posix_spawnp : api.posix_spawn;
        const int rc = fn(&pid, argv[0].c_str(), &actions, &attr, args.data(), env.empty() ? environ : envp.data());
        posix_spawnattr_destroy(&attr);
        posix_spawn_file_actions_destroy(&actions);
        if (rc != 0) {
            return make_error("err_process_start", {argv[0], errno_text(rc)});
        }
        return static_cast<int>(pid);
    }

    // fork/execve with a user switch (BM-5); everything the child needs is prepared before the fork.
    static Expected<int> fork_as(const std::string& user, const std::vector<std::string>& argv, int out, int err)
    {
        auto& api = posix_api();
        auto planned = child_plan(user, argv);
        if (!planned) {
            return planned.error();
        }
        auto& plan = *planned;
        int report[2] = {-1, -1};
        plan->null_fd = api.open("/dev/null", O_RDONLY | O_CLOEXEC);
        if (plan->null_fd < 0 || api.pipe(report) != 0) {
            const int error = errno;
            close_all({plan->null_fd, report[0], report[1]});
            return make_error("err_process_start", {argv[0], errno_text(error)});
        }
        api.fcntl(report[0], F_SETFD, FD_CLOEXEC);
        api.fcntl(report[1], F_SETFD, FD_CLOEXEC);
        plan->out_fd = out;
        plan->err_fd = err;
        plan->report_fd = report[1];
        const pid_t pid = api.fork();
        if (pid == 0) {
            exec_child(*plan);
        }
        const int fork_error = errno;
        close_all({plan->null_fd, report[1]});
        if (pid < 0) {
            close_all({report[0]});
            return make_error("err_process_start", {argv[0], errno_text(fork_error)});
        }
        int child_error = 0;
        ssize_t n = 0;
        while ((n = api.read(report[0], &child_error, sizeof child_error)) < 0 && errno == EINTR) {
        }
        close_all({report[0]});
        if (n == static_cast<ssize_t>(sizeof child_error)) {
            int status = 0;
            api.waitpid(pid, &status, 0);
            return make_error("err_process_start", {argv[0], errno_text(child_error)});
        }
        return static_cast<int>(pid);
    }

    void fail(Error error, std::function<void(ProcessResult)> done)
    {
        ProcessResult r;
        r.start_error = std::move(error);
        loop_.post([r = std::move(r), done = std::move(done)] { done(r); });
    }

    void finish(const std::shared_ptr<Child>& child)
    {
        int status = 0;
        while (posix_api().waitpid(child->pid, &status, 0) < 0 && errno == EINTR) {
        }
        drain(child->out, child->result.out);
        drain(child->err, child->result.err);
        loop_.unwatch_fd(child->out);
        loop_.unwatch_fd(child->err);
        close_all({child->out, child->err});
        loop_.cancel_timer(child->timeout_timer);
        loop_.cancel_timer(child->kill_timer);
        child->result.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        auto done = std::move(child->done);
        done(std::move(child->result));
    }

    PosixLoop& loop_;
};

} // namespace

Expected<std::unique_ptr<ChildPlan>> child_plan(const std::string& user, const std::vector<std::string>& argv)
{
    auto& api = posix_api();
    auto plan = std::make_unique<ChildPlan>();
    passwd pw{};
    passwd* found = nullptr;
    std::vector<char> buffer(16384);
    const int rc = api.getpwnam_r(user.c_str(), &pw, buffer.data(), buffer.size(), &found);
    if (rc != 0 || found == nullptr) {
        return make_error("err_unknown_user", {user});
    }
    plan->uid = pw.pw_uid;
    plan->gid = pw.pw_gid;
    std::vector<group_id> groups(1024);
    int count = static_cast<int>(groups.size());
    if (api.getgrouplist(user.c_str(), static_cast<group_id>(pw.pw_gid), groups.data(), &count) < 0) {
        return make_error("err_unknown_user", {user});
    }
    for (int i = 0; i < count; ++i) {
        plan->groups.push_back(static_cast<gid_t>(groups[static_cast<std::size_t>(i)]));
    }
    plan->path = argv[0];
    if (argv[0].find('/') == std::string::npos) {
        const char* path = std::getenv("PATH");
        plan->path.clear();
        for (const auto& dir : split(path != nullptr ? path : "/usr/bin:/bin", ':')) {
            const auto candidate = (dir.empty() ? std::string(".") : dir) + "/" + argv[0];
            if (api.access(candidate.c_str(), X_OK) == 0) {
                plan->path = candidate;
                break;
            }
        }
        if (plan->path.empty()) {
            return make_error("err_process_start", {argv[0], errno_text(ENOENT)});
        }
    }
    plan->args = argv;
    for (char** e = environ; *e != nullptr; ++e) {
        if (std::strncmp(*e, "HOME=", 5) != 0) {
            plan->env.emplace_back(*e);
        }
    }
    plan->env.push_back(std::string("HOME=") + pw.pw_dir);
    for (auto& a : plan->args) {
        plan->arg_ptrs.push_back(a.data());
    }
    plan->arg_ptrs.push_back(nullptr);
    for (auto& e : plan->env) {
        plan->env_ptrs.push_back(e.data());
    }
    plan->env_ptrs.push_back(nullptr);
    return plan;
}

void exec_child(const ChildPlan& p)
{
    // Only async-signal-safe calls between fork and exec.
    auto& api = posix_api();
    // Ignored and blocked signals survive exec; the service ignores or blocks its stop signals.
    for (int s = 1; s < NSIG; ++s) {
        if (s != SIGKILL && s != SIGSTOP) {
            api.signal(s, SIG_DFL);
        }
    }
    sigset_t none;
    sigemptyset(&none);
    api.sigprocmask(SIG_SETMASK, &none, nullptr);
    if (api.dup2(p.null_fd, 0) >= 0 && api.dup2(p.out_fd, 1) >= 0 && api.dup2(p.err_fd, 2) >= 0 &&
        api.setgroups(static_cast<int>(p.groups.size()), p.groups.data()) == 0 && api.setgid(p.gid) == 0 &&
        api.setuid(p.uid) == 0) {
        api.execve(p.path.c_str(), p.arg_ptrs.data(), p.env_ptrs.data());
    }
    const int error = errno;
    (void)!api.write(p.report_fd, &error, sizeof error);
    api._exit(127);
}

std::unique_ptr<ProcessRunner> make_process_runner(EventLoop& loop)
{
    return std::make_unique<PosixProcessRunner>(static_cast<PosixLoop&>(loop));
}

} // namespace wolng
