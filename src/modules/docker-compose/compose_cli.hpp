// SPDX-License-Identifier: AGPL-3.0-or-later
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
