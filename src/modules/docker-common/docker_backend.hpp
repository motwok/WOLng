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

#include "modules/docker-common/transport.hpp"
#include "sdk/machines.hpp"

#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace wolng {

struct DockerContainer {
    std::string id;
    std::string name; // Names[0] without '/'
    std::string state;
    std::string project;         // com.docker.compose.project
    std::string service;         // com.docker.compose.service
    std::string working_dir;     // com.docker.compose.project.working_dir
    std::vector<Mac> label_macs; // de.mo2000.wolng.mac
    std::vector<Mac> network_macs;

    bool running() const; // DK-5
};

// Path prefix "/v<version>" from the answer of GET /version (DK-2).
Expected<std::string> docker_api_prefix(std::string_view version_json);

// GET /containers/json?all=1 (DK-3).
Expected<std::vector<DockerContainer>> parse_containers(std::string_view json);

// Containers as machines (DK-3).
std::vector<Machine> docker_machines(const std::vector<DockerContainer>& containers);

// Status and message of an error answer.
Error docker_error(const HttpResponse& response);

// Action update (UPD-2).
struct ContainerInfo {
    std::string id;
    std::string name;
    std::string image_id;  // Image
    std::string reference; // Config.Image
    bool running = false;
    bool compose = false; // com.docker.compose.project
};

Expected<ContainerInfo> parse_inspect(std::string_view json);

// The reference to pull: without a tag with :latest.
std::string pull_reference(const std::string& reference);

std::string url_component(std::string_view text);

// The first error in the JSON lines of POST /images/create.
std::optional<std::string> pull_error(std::string_view stream);

struct RecreatePlan {
    std::string create_body;                                  // POST /containers/create, with the first network
    std::vector<std::pair<std::string, std::string>> connect; // further networks: name, EndpointConfig
};

// The configuration of the container without the defaults of its old image (UPD-2 step 4).
Expected<RecreatePlan> recreate_plan(std::string_view container_json, std::string_view old_image_json,
                                     const std::string& reference);

// Engine API with the version prefix (DK-1, DK-2); thread-safe.
class DockerApi {
public:
    explicit DockerApi(std::shared_ptr<DockerTransport> transport);

    // GET /version once, or again with refresh.
    Expected<std::string> prefix(bool refresh);
    Expected<std::vector<DockerContainer>> containers(const std::string& prefix);
    Expected<HttpResponse> request(std::string_view method, const std::string& target, const std::string& body = {});

private:
    std::shared_ptr<DockerTransport> transport_;
    std::mutex mutex_;
    std::optional<std::string> prefix_;
};

// Containers over the Engine API (spec 13b).
class DockerBackend final : public NativeBackend {
public:
    explicit DockerBackend(std::shared_ptr<DockerTransport> transport);

    Expected<std::vector<Machine>> list() override;
    Outcome perform(const Machine& machine, Action action) override;
    Expected<std::string> state(const Machine& machine) override;
    // No update of containers of a Compose project (UPD-2).
    bool supports(const Machine& machine, Action action) const override;

private:
    Outcome update(const std::string& prefix, const std::string& id);

    DockerApi api_;
    mutable std::mutex mutex_;
    std::set<std::string> compose_managed_;
};

} // namespace wolng
