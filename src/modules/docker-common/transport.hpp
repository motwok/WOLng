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
