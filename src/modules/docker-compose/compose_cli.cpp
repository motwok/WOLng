// SPDX-License-Identifier: AGPL-3.0-or-later
#include "modules/docker-compose/compose_cli.hpp"

namespace wolng {

namespace {

// Runs each call in an event loop of its own, so the platform runner keeps its timeout and output limits.
class LoopCli final : public ComposeCli {
public:
    LoopCli(std::vector<std::string> command, std::vector<std::string> env)
        : command_(std::move(command)), env_(std::move(env))
    {
    }

    const std::string& program() const override { return command_.front(); }

    ProcessResult run(const std::vector<std::string>& args, std::chrono::seconds timeout) override
    {
        auto loop = make_event_loop();
        auto runner = make_process_runner(*loop);
        auto argv = command_;
        argv.insert(argv.end(), args.begin(), args.end());
        ProcessResult result;
        bool finished = false;
        runner->run_env(argv, env_, timeout, [&](ProcessResult r) {
            result = std::move(r);
            finished = true;
            loop->stop();
        });
        if (!finished) {
            loop->run();
        }
        return result;
    }

private:
    std::vector<std::string> command_;
    std::vector<std::string> env_;
};

} // namespace

std::shared_ptr<ComposeCli> make_compose_cli(std::vector<std::string> command, std::vector<std::string> env)
{
    return std::make_shared<LoopCli>(std::move(command), std::move(env));
}

std::string docker_host(const std::string& socket)
{
#if defined(_WIN32)
    std::string path = socket;
    for (auto& ch : path) {
        if (ch == '\\') {
            ch = '/';
        }
    }
    return "npipe://" + path;
#else
    return "unix://" + socket;
#endif
}

} // namespace wolng
