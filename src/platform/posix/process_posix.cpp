// SPDX-License-Identifier: AGPL-3.0-or-later
#include "platform/posix/api.hpp"
#include "platform/posix/loop.hpp"

#include <cerrno>
#include <memory>

extern char** environ;

namespace wolng {

namespace {

constexpr std::size_t max_output = 64 * 1024;

struct Child {
    int pid = -1;
    int out = -1;
    int err = -1;
    bool exited = false;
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

class PosixProcessRunner final : public ProcessRunner {
public:
    explicit PosixProcessRunner(PosixLoop& loop) : loop_(loop) {}

    void run(const std::vector<std::string>& argv, std::chrono::seconds timeout,
             std::function<void(ProcessResult)> done) override
    {
        auto& api = posix_api();
        int out[2] = {-1, -1};
        int err[2] = {-1, -1};
        if (api.pipe(out) != 0 || api.pipe(err) != 0) {
            const int error = errno;
            close_all({out[0], out[1], err[0], err[1]});
            fail(argv, error, std::move(done));
            return;
        }
        for (int fd : {out[0], err[0]}) {
            api.fcntl(fd, F_SETFD, FD_CLOEXEC);
            api.fcntl(fd, F_SETFL, O_NONBLOCK);
        }
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
        posix_spawn_file_actions_adddup2(&actions, out[1], 1);
        posix_spawn_file_actions_adddup2(&actions, err[1], 2);
        posix_spawn_file_actions_addclose(&actions, out[1]);
        posix_spawn_file_actions_addclose(&actions, err[1]);
        posix_spawn_file_actions_addclose(&actions, out[0]);
        posix_spawn_file_actions_addclose(&actions, err[0]);

        std::vector<char*> args;
        for (const auto& a : argv) {
            args.push_back(const_cast<char*>(a.c_str()));
        }
        args.push_back(nullptr);
        pid_t pid = -1;
        const auto spawn = argv[0].find('/') == std::string::npos ? api.posix_spawnp : api.posix_spawn;
        const int rc = spawn(&pid, argv[0].c_str(), &actions, nullptr, args.data(), environ);
        posix_spawn_file_actions_destroy(&actions);
        close_all({out[1], err[1]});
        if (rc != 0) {
            close_all({out[0], err[0]});
            fail(argv, rc, std::move(done));
            return;
        }

        auto child = std::make_shared<Child>();
        child->pid = pid;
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
        const auto st = loop_.watch_exit(pid, [this, child] { finish(child); });
        if (!st) {
            // Without an exit notification the child is reaped by waiting here.
            finish(child);
        }
    }

private:
    static void close_all(std::initializer_list<int> fds)
    {
        for (int fd : fds) {
            if (fd >= 0) {
                posix_api().close(fd);
            }
        }
    }

    void fail(const std::vector<std::string>& argv, int error, std::function<void(ProcessResult)> done)
    {
        ProcessResult r;
        r.start_error = make_error("err_process_start", {argv[0], errno_text(error)});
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

std::unique_ptr<ProcessRunner> make_process_runner(EventLoop& loop)
{
    return std::make_unique<PosixProcessRunner>(static_cast<PosixLoop&>(loop));
}

} // namespace wolng
