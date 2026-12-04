// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "sdk/module.hpp"

namespace wolng {

// The module docker-compose (spec 13c).
std::unique_ptr<Module> make_docker_compose_module(ModuleHost& host);

} // namespace wolng
