// SPDX-License-Identifier: AGPL-3.0-or-later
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
