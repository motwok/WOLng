// SPDX-License-Identifier: AGPL-3.0-or-later
#include "modules/builtin.hpp"

#include "modules/command/command_platform.hpp"
#include "modules/host/host_module.hpp"

namespace wolng {

ModuleSet builtin_modules()
{
    ModuleSet set;
    set.modules = {make_host_module};
    set.profiles = make_command_module;
    return set;
}

} // namespace wolng
