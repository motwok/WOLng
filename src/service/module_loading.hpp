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
