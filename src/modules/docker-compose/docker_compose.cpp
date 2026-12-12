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

#include "modules/docker-compose/docker_compose.hpp"

#include "core/text.hpp"
#include "modules/docker-compose/compose_backend.hpp"

namespace wolng {

ComposeReport compose_report(ModuleHost& host)
{
    return [&host](const std::string& directory, const Error& error) {
        host.loop().post([&host, directory, error] {
            Event e{"stack_invalid", Level::warn, {}};
            e.add("directory", directory).add("error", render(host.translator(), error));
            host.log().write(e);
        });
    };
}

std::unique_ptr<Module> make_docker_compose_module(ModuleHost& host)
{
    return std::make_unique<MachineModule>(
        "docker-compose", host,
        [&host](const ServiceConfig& c) -> std::shared_ptr<MachinePlatform> {
            if (!c.compose_enabled.value_or(true)) {
                return nullptr;
            }
            // Checked when the configuration was loaded (CFG-8).
            auto cli = make_compose_cli(parse_command(c.compose_command).value(),
                                        {"DOCKER_HOST=" + docker_host(c.docker_socket)});
            return native_platform(
                "compose", c.compose_enabled, c.docker_timeout,
                std::make_shared<ComposeBackend>(make_docker_transport(c.docker_socket), std::move(cli),
                                                 c.compose_stacks, std::chrono::seconds(c.docker_timeout),
                                                 std::chrono::seconds(c.docker_update_timeout), compose_report(host)),
                host, c.docker_update_timeout);
        },
        [](const ServiceConfig& c) {
            return std::to_string(c.compose_enabled ? *c.compose_enabled : 2) + "|" + c.docker_socket + "|" +
                   std::to_string(c.docker_timeout) + "|" + std::to_string(c.docker_update_timeout) + "|" +
                   c.compose_command + "|" + join(c.compose_stacks, "\n");
        });
}

} // namespace wolng
