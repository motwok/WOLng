// SPDX-License-Identifier: AGPL-3.0-or-later
#include "modules/docker-compose/docker_compose.hpp"

#include "modules/docker-common/docker_backend.hpp"

namespace wolng {

std::unique_ptr<Module> make_docker_compose_module(ModuleHost& host)
{
    return std::make_unique<MachineModule>(
        "docker-compose", host,
        [&host](const ServiceConfig& c) -> std::shared_ptr<MachinePlatform> {
            if (!c.compose_enabled.value_or(true)) {
                return nullptr;
            }
            return native_platform("compose", c.compose_enabled, c.docker_timeout,
                                   std::make_shared<DockerBackend>(make_docker_transport(c.docker_socket), true), host);
        },
        [](const ServiceConfig& c) {
            return std::to_string(c.compose_enabled ? *c.compose_enabled : 2) + "|" + c.docker_socket + "|" +
                   std::to_string(c.docker_timeout);
        });
}

} // namespace wolng
