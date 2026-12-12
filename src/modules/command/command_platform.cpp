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

#include <algorithm>

namespace wolng {

CommandPlatform::CommandPlatform(Profile profile, ProcessRunner& runner, Logger& log)
    : profile_(std::move(profile)), runner_(runner), log_(log)
{
}

void CommandPlatform::run(const std::string& command, const CommandValues& values, RunDone done)
{
    // Commands were checked when the configuration was loaded (CFG-8).
    const auto argv = expand_command(parse_command(command).value(), values);
    auto finished = [program = argv[0], done = std::move(done)](ProcessResult r) {
        std::optional<Error> error;
        if (r.start_error) {
            error = r.start_error;
        } else if (r.timed_out) {
            error = make_error("err_process_timeout", {program});
        } else if (r.exit_code != 0) {
            error = make_error("err_process_exit", {program, std::to_string(r.exit_code), first_line(r.err)});
        }
        done(r, error);
    };
    const std::chrono::seconds timeout(profile_.timeout);
    if (profile_.run_as.empty()) {
        runner_.run(argv, timeout, std::move(finished));
    } else {
        runner_.run_as(profile_.run_as, argv, timeout, std::move(finished));
    }
}

void CommandPlatform::load(std::function<void(Expected<std::vector<Machine>>)> done)
{
    run(profile_.list, {}, [this, done = std::move(done)](const ProcessResult& r, const std::optional<Error>& error) {
        if (error) {
            done(*error);
            return;
        }
        auto list = parse_machine_list(r.out);
        for (const auto& line : list.bad_lines) {
            Event e{"cache_bad_line", Level::warn, {}};
            e.add("platform", profile_.name).add("line", line);
            log_.write(e);
        }
        done(std::move(list.machines));
    });
}

void CommandPlatform::perform(const Machine& machine, const Mac& mac, Action action, std::function<void(Outcome)> done)
{
    const CommandValues values{format_mac(mac), machine.id, machine.name};
    auto execute = [this, values, action, done] {
        run(profile_.command(action), values, [done](const ProcessResult& r, const std::optional<Error>& error) {
            Outcome o = error ? Outcome::failed(*error, r.timed_out ? "timeout" : "") : Outcome{};
            o.out = r.out;
            o.err = r.err;
            done(o);
        });
    };
    if (profile_.status.empty()) {
        execute();
        return;
    }
    run(profile_.status, values,
        [this, action, done, execute](const ProcessResult& r, const std::optional<Error>& error) {
            if (error) {
                auto o = Outcome::failed(*error, r.timed_out ? "timeout" : "");
                o.out = r.out;
                o.err = r.err;
                done(o);
                return;
            }
            const auto state = first_line(r.out);
            const auto& states = profile_.running_states;
            const bool running = std::find(states.begin(), states.end(), state) != states.end();
            if (!allowed_when(running, action)) {
                done(Outcome::unchanged(state));
                return;
            }
            execute();
        });
}

void CommandPlatform::state(const Machine& machine, std::function<void(Expected<std::string>)> done)
{
    if (profile_.status.empty()) {
        done(std::string("-"));
        return;
    }
    run(profile_.status, {"", machine.id, machine.name},
        [done = std::move(done)](const ProcessResult& r, const std::optional<Error>& error) {
            if (error) {
                done(*error);
                return;
            }
            done(first_line(r.out));
        });
}

std::unique_ptr<Module> make_command_module(ModuleHost& host, const Profile& profile)
{
    return std::make_unique<MachineModule>(
        profile.name, host,
        [&host, profile](const ServiceConfig&) {
            return std::make_shared<CommandPlatform>(profile, host.runner(), host.log());
        },
        [](const ServiceConfig&) { return std::string(); });
}

} // namespace wolng
