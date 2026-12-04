// SPDX-License-Identifier: AGPL-3.0-or-later
#include "machines/platforms.hpp"

#include "cmdmod/command_platform.hpp"
#include "docker/docker_backend.hpp"
#include "relay/relay.hpp"

namespace wolng {

std::shared_ptr<MachinePlatform> native_platform(std::string name, const std::optional<bool>& enabled,
                                                 std::uint32_t timeout, std::shared_ptr<NativeBackend> backend,
                                                 const PlatformDeps& deps)
{
    return std::make_shared<NativePlatform>(std::move(name), enabled.value_or(false), std::chrono::seconds(timeout),
                                            std::move(backend), deps.loop, deps.worker);
}

PlatformList machine_platforms(const ServiceConfig& c, const PlatformDeps& deps, const NativeFactory& native)
{
    PlatformList out = native(c, deps);
    if (c.docker_enabled.value_or(true)) {
        auto transport = make_docker_transport(c.docker_socket);
        out.push_back(native_platform("docker", c.docker_enabled, c.docker_timeout,
                                      std::make_shared<DockerBackend>(transport, false), deps));
        out.push_back(native_platform("compose", c.docker_enabled, c.docker_timeout,
                                      std::make_shared<DockerBackend>(transport, true), deps));
    }
    for (const auto& p : c.profiles) {
        out.push_back(std::make_shared<CommandPlatform>(p, deps.runner, deps.log));
    }
    return out;
}

int machine_service_main(ProgramKind kind, int argc, char** argv, NativeFactory native)
{
    auto extension = [native](EventLoop& loop, ProcessRunner& runner, Logger& log,
                              const Translator* translator) -> std::unique_ptr<ReceiverExtension> {
        return std::make_unique<MachineService>(
            loop, log, system_clock(), translator,
            [&loop, &runner, &log, native](const ServiceConfig& c) {
                return machine_platforms(c, PlatformDeps{loop, runner, log, thread_worker()}, native);
            },
            std::make_unique<Relay>(loop, make_udp_sender(), resolve_host, system_clock(), translator));
    };
    return service_main(kind, argc, argv, extension, [native](ServiceCliEnv& env) {
        env.list_machines = [native, &env](const ServiceConfig& c) {
            auto loop = make_event_loop();
            auto runner = make_process_runner(*loop);
            auto sink = make_console_sink();
            Logger log(*sink, Level::warn);
            const auto platforms = machine_platforms(c, PlatformDeps{*loop, *runner, log, thread_worker()}, native);
            return list_machines(platforms, *loop, env.translator);
        };
    });
}

} // namespace wolng
