// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "modules/docker-common/transport.hpp"
#include "sdk/machines.hpp"

#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace wolng {

struct DockerContainer {
    std::string id;
    std::string name; // Names[0] without '/'
    std::string state;
    std::string project; // com.docker.compose.project
    std::string service; // com.docker.compose.service
    std::vector<std::string> depends_on;
    std::vector<Mac> label_macs; // de.mo2000.wolng.mac
    std::vector<Mac> stack_macs; // de.mo2000.wolng.stack.mac
    std::vector<Mac> network_macs;

    bool running() const; // DK-5
};

// Path prefix "/v<version>" from the answer of GET /version (DK-2).
Expected<std::string> docker_api_prefix(std::string_view version_json);

// GET /containers/json?all=1 (DK-3).
Expected<std::vector<DockerContainer>> parse_containers(std::string_view json);

// Containers (docker) or stacks with a stack label (compose) as machines (MACH-5).
std::vector<Machine> docker_machines(const std::vector<DockerContainer>& containers, bool compose);

// Containers of a stack in start order: services after their dependencies, then by name (DK-6).
std::vector<DockerContainer> stack_order(std::vector<DockerContainer> containers);

// Docker Engine API (spec 13b): one backend for the platform docker, one for compose.
class DockerBackend final : public NativeBackend {
public:
    DockerBackend(std::shared_ptr<DockerTransport> transport, bool compose);

    Expected<std::vector<Machine>> list() override;
    Outcome perform(const Machine& machine, Action action) override;
    Expected<std::string> state(const Machine& machine) override;

private:
    Expected<std::string> prefix(bool refresh);
    Expected<std::vector<DockerContainer>> containers(const std::string& prefix);
    // POST to a container; executed, unchanged (304) or failed (DK-4).
    Outcome post(const std::string& prefix, const DockerContainer& c, Action action);
    Outcome perform_stack(const std::string& prefix, std::vector<DockerContainer> stack, Action action);

    std::shared_ptr<DockerTransport> transport_;
    bool compose_;
    std::mutex mutex_;
    std::optional<std::string> prefix_;
};

} // namespace wolng
