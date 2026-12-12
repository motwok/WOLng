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

#include "platform/platform.hpp"

#include <chrono>
#include <memory>
#include <string>
#include <vector>

namespace wolng {

// The Compose CLI (COMP-1): blocking, on the calling worker thread.
class ComposeCli {
public:
    virtual ~ComposeCli() = default;
    virtual const std::string& program() const = 0;
    // <command> <args>
    virtual ProcessResult run(const std::vector<std::string>& args, std::chrono::seconds timeout) = 0;
};

// command: the parsed [compose] command; env: added to the environment of the service.
std::shared_ptr<ComposeCli> make_compose_cli(std::vector<std::string> command, std::vector<std::string> env);

// DOCKER_HOST for a socket or named pipe of [docker] socket.
std::string docker_host(const std::string& socket);

} // namespace wolng
