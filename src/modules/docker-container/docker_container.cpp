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

#include "modules/docker-container/docker_container.hpp"

#include "modules/docker-common/docker_backend.hpp"

namespace wolng {

std::unique_ptr<Module> make_docker_container_module(ModuleHost& host)
{
    return std::make_unique<MachineModule>(
        "docker-container", host,
        [&host](const ServiceConfig& c) -> std::shared_ptr<MachinePlatform> {
            if (!c.docker_enabled.value_or(true)) {
                return nullptr;
            }
            return native_platform("docker", c.docker_enabled, c.docker_timeout,
                                   std::make_shared<DockerBackend>(make_docker_transport(c.docker_socket)), host,
                                   c.docker_update_timeout);
        },
        [](const ServiceConfig& c) {
            return std::to_string(c.docker_enabled ? *c.docker_enabled : 2) + "|" + c.docker_socket + "|" +
                   std::to_string(c.docker_timeout) + "|" + std::to_string(c.docker_update_timeout);
        });
}

} // namespace wolng
