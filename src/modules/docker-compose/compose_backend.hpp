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

#include "modules/docker-common/docker_backend.hpp"
#include "modules/docker-compose/compose_cli.hpp"

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace wolng {

// A stack from `config --format json` (COMP-2).
struct ComposeProject {
    std::string name;
    std::string directory;
    std::vector<std::string> services;
    std::vector<Mac> macs; // de.mo2000.wolng.stack.mac
};

Expected<ComposeProject> parse_compose_config(std::string_view json, const std::string& directory);

// Output of `version --short` is at least 2.20 (COMP-1); nullopt if unreadable.
std::optional<bool> compose_version_ok(std::string_view text);

// * and ? on one path part.
bool wildcard_match(std::string_view pattern, std::string_view name);

// Directories of a [compose] stacks entry that contain a Compose file (COMP-2), sorted.
Expected<std::vector<std::string>> stack_directories(const std::string& pattern);

// stack_invalid of a directory (COMP-2); called on a worker thread.
using ComposeReport = std::function<void(const std::string& directory, const Error& error)>;

// Stacks over the Compose CLI, state over the Engine API (spec 13c).
class ComposeBackend final : public NativeBackend {
public:
    ComposeBackend(std::shared_ptr<DockerTransport> transport, std::shared_ptr<ComposeCli> cli,
                   std::vector<std::string> stacks, std::chrono::seconds timeout, std::chrono::seconds update_timeout,
                   ComposeReport report);

    Expected<std::vector<Machine>> list() override;
    Outcome perform(const Machine& machine, Action action) override;
    Expected<std::string> state(const Machine& machine) override;
    // All actions, update too (UPD-3).
    bool supports(const Machine& machine, Action action) const override;

private:
    Expected<std::vector<ComposeProject>> scan();
    std::optional<Error> check_cli();
    void invalid(const std::string& directory, const Error& error);
    Outcome run(const ComposeProject& project, const std::vector<std::string>& command, std::chrono::seconds timeout);

    DockerApi api_;
    std::shared_ptr<ComposeCli> cli_;
    std::vector<std::string> stacks_;
    std::chrono::seconds timeout_;
    std::chrono::seconds update_timeout_;
    ComposeReport report_;
    std::mutex mutex_;
    std::map<std::string, ComposeProject> projects_;
};

} // namespace wolng
