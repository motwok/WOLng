// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "sdk/module.hpp"

namespace wolng {

// The module docker-portainer (spec 13d).
std::unique_ptr<Module> make_docker_portainer_module(ModuleHost& host);

} // namespace wolng
