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

#include "modules/docker-portainer/docker_portainer.hpp"

#include "modules/docker-portainer/portainer_backend.hpp"

#include <algorithm>
#include <functional>

namespace wolng {

std::unique_ptr<Module> make_docker_portainer_module(ModuleHost& host)
{
    return std::make_unique<MachineModule>(
        "docker-portainer", host,
        [&host](const ServiceConfig& c) -> std::shared_ptr<MachinePlatform> {
            if (!c.portainer_enabled.value_or(true) || c.portainer_url.empty()) {
                return nullptr; // without url no targets (PORT-1)
            }
            auto key = host.secret(c.portainer_api_key);
            const auto limit = std::chrono::seconds(std::max(c.portainer_timeout, c.portainer_update_timeout));
            auto transport =
                key ? make_curl_transport(c.portainer_url, std::move(*key), c.portainer_verify_tls, limit) : nullptr;
            return native_platform("portainer", c.portainer_enabled, c.portainer_timeout,
                                   std::make_shared<PortainerBackend>(std::move(transport), c.portainer_api_key), host,
                                   c.portainer_update_timeout);
        },
        [&host](const ServiceConfig& c) {
            // A changed secret builds the platform again.
            const auto key = host.secret(c.portainer_api_key);
            const auto fingerprint =
                key ? std::to_string(std::hash<std::string_view>{}(
                          std::string_view(reinterpret_cast<const char*>(key->bytes().data()), key->bytes().size())))
                    : std::string("-");
            return std::to_string(c.portainer_enabled ? *c.portainer_enabled : 2) + "|" + c.portainer_url + "|" +
                   c.portainer_api_key + "|" + fingerprint + "|" + (c.portainer_verify_tls ? "1" : "0") + "|" +
                   std::to_string(c.portainer_timeout) + "|" + std::to_string(c.portainer_update_timeout);
        });
}

} // namespace wolng
