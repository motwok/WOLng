// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "modules/docker-compose/compose_backend.hpp"
#include "sdk/module.hpp"

namespace wolng {

// The module docker-compose (spec 13c).
std::unique_ptr<Module> make_docker_compose_module(ModuleHost& host);

// Logs stack_invalid on the loop thread.
ComposeReport compose_report(ModuleHost& host);

} // namespace wolng
