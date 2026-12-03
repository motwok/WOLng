// SPDX-License-Identifier: AGPL-3.0-or-later
#include "platform/macos/host_macos.hpp"

#include "platform/macos/api.hpp"
#include "platform/posix/api.hpp"
#include "platform/posix/host_posix.hpp"

#include <vector>

namespace wolng {

std::vector<int> processes_with_path(const std::string& path)
{
    auto& api = mac_api();
    std::vector<int> pids(4096);
    const int n = api.proc_listallpids(pids.data(), static_cast<int>(pids.size() * sizeof(int)));
    std::vector<int> out;
    for (int i = 0; i < n && i < static_cast<int>(pids.size()); ++i) {
        char buffer[PROC_PIDPATHINFO_MAXSIZE] = {};
        if (pids[static_cast<std::size_t>(i)] > 0 &&
            api.proc_pidpath(pids[static_cast<std::size_t>(i)], buffer, sizeof buffer) > 0 && path == buffer) {
            out.push_back(pids[static_cast<std::size_t>(i)]);
        }
    }
    return out;
}

MacHostControl::MacHostControl(ProcessRunner& runner, EventLoop& loop, std::string program)
    : runner_(runner), loop_(loop), program_(std::move(program))
{
}

bool MacHostControl::terminate_scheduled()
{
    // shutdown(8) keeps running in the background until the time is reached (E-52).
    const auto pids = processes_with_path(program_);
    for (int pid : pids) {
        posix_api().kill(pid, SIGTERM);
    }
    return !pids.empty();
}

void MacHostControl::schedule(Action action, std::uint32_t delay_seconds, const std::string& message,
                              std::function<void(Status)> done)
{
    terminate_scheduled();
    const std::string mode = action == Action::restart ? "-r" : "-h";
    runner_.run({program_, mode, shutdown_when(delay_seconds), message}, std::chrono::seconds(30),
                [program = program_, done = std::move(done)](ProcessResult r) { done(process_status(program, r)); });
}

void MacHostControl::cancel(std::function<void(Expected<bool>)> done)
{
    const bool any = terminate_scheduled();
    loop_.post([done = std::move(done), any] { done(any); });
}

} // namespace wolng
