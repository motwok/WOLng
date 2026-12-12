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
