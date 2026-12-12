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

#pragma once

#include "sdk/machines.hpp"

namespace wolng {

// Own profile of the command module (spec 13): commands without a shell, event-driven, no worker thread.
class CommandPlatform final : public MachinePlatform {
public:
    CommandPlatform(Profile profile, ProcessRunner& runner, Logger& log);

    const std::string& name() const override { return profile_.name; }
    bool named() const override { return true; }
    bool supports(const Machine&, Action action) const override { return !profile_.command(action).empty(); }
    void load(std::function<void(Expected<std::vector<Machine>>)> done) override;
    void perform(const Machine& machine, const Mac& mac, Action action, std::function<void(Outcome)> done) override;
    void state(const Machine& machine, std::function<void(Expected<std::string>)> done) override;

private:
    // Runs a configured command; the error is set for a failed start, a timeout or exit code != 0 (BM-5).
    using RunDone = std::function<void(const ProcessResult&, const std::optional<Error>&)>;
    void run(const std::string& command, const CommandValues& values, RunDone done);

    Profile profile_;
    ProcessRunner& runner_;
    Logger& log_;
};

// One instance of the module command for a profile (spec 13); its name is the profile name.
std::unique_ptr<Module> make_command_module(ModuleHost& host, const Profile& profile);

} // namespace wolng
