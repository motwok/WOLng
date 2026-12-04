// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "machines/machines.hpp"
#include "service/daemon.hpp"

namespace wolng {

struct PlatformDeps {
    EventLoop& loop;
    ProcessRunner& runner;
    Logger& log;
    Worker& worker;
};

// Native platforms of the program (hyperv, libvirt) from the configuration.
using NativeFactory = std::function<PlatformList(const ServiceConfig& config, const PlatformDeps& deps)>;

// Native platform with its timeout; named = switched on explicitly (MACH-1).
std::shared_ptr<MachinePlatform> native_platform(std::string name, const std::optional<bool>& enabled,
                                                 std::uint32_t timeout, std::shared_ptr<NativeBackend> backend,
                                                 const PlatformDeps& deps);

// All platforms of W1/W2 in order: native, docker, compose, own profiles (MACH-1).
PlatformList machine_platforms(const ServiceConfig& config, const PlatformDeps& deps, const NativeFactory& native);

// main() of W1/W2: the machine service with the relay as receiver extension, machine list and target resolution.
int machine_service_main(ProgramKind kind, int argc, char** argv, NativeFactory native);

} // namespace wolng
