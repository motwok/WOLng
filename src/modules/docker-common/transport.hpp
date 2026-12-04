// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "modules/docker-common/http.hpp"

#include <memory>
#include <string>
#include <string_view>

namespace wolng {

// HTTP to the Docker Engine (DK-1); blocking, thread-safe, one connection per request.
class DockerTransport {
public:
    virtual ~DockerTransport() = default;
    // body: JSON, empty for none.
    virtual Expected<HttpResponse> request(std::string_view method, const std::string& target,
                                           const std::string& body = {}) = 0;
};

// Unix socket (Linux, macOS) or named pipe (Windows).
std::shared_ptr<DockerTransport> make_docker_transport(const std::string& socket);

} // namespace wolng
