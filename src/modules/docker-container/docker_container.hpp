// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "sdk/module.hpp"

namespace wolng {

// The module docker-container (spec 13b).
std::unique_ptr<Module> make_docker_container_module(ModuleHost& host);

} // namespace wolng
