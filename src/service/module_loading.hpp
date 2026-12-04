// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "sdk/module.hpp"
#include "service/cli.hpp"

#include <string>
#include <vector>

namespace wolng {

struct LoadedModules {
    std::vector<ModuleFactory> factories;
    std::vector<ModuleInfo> infos; // loaded and skipped
};

// Every module binary of the folder (LOAD-2, LOAD-3); builtin: names of the modules linked into wolngd.
LoadedModules load_modules(ModuleLoader& loader, const std::vector<std::string>& builtin, Logger& log);

} // namespace wolng
