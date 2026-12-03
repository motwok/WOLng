// SPDX-License-Identifier: AGPL-3.0-or-later
#include "machines/platforms.hpp"
#if defined(__linux__)
#include "libvirt/libvirt_backend.hpp"
#endif

int main(int argc, char** argv)
{
    return wolng::machine_service_main(wolng::ProgramKind::vmd, argc, argv,
                                       [](const wolng::ServiceConfig& c, const wolng::PlatformDeps& deps) {
#if defined(__linux__)
                                           return wolng::libvirt_platforms(c, deps);
#else
                                           (void)c;
                                           (void)deps;
                                           return wolng::PlatformList{};
#endif
                                       });
}
