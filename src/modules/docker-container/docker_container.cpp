// SPDX-License-Identifier: AGPL-3.0-or-later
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
