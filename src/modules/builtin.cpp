// SPDX-License-Identifier: AGPL-3.0-or-later
#include "modules/builtin.hpp"

#include "modules/command/command_platform.hpp"
#include "modules/docker-compose/docker_compose.hpp"
#include "modules/docker-container/docker_container.hpp"
#include "modules/host/host_module.hpp"
#include "modules/relay/relay.hpp"
#if defined(_WIN32)
#include "modules/hyperv/hyperv_backend.hpp"
#elif defined(__linux__)
#include "modules/libvirt/libvirt_backend.hpp"
#endif

namespace wolng {

ModuleSet builtin_modules()
{
    ModuleSet set;
    set.modules = {make_host_module, make_relay_module, make_docker_container_module, make_docker_compose_module};
#if defined(_WIN32)
    set.modules.push_back(make_hyperv_module);
#elif defined(__linux__)
    set.modules.push_back(make_libvirt_module);
#endif
    set.profiles = make_command_module;
    return set;
}

} // namespace wolng
