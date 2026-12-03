// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "platform/platform.hpp"

#include <string>
#include <vector>

namespace wolng {

// PIDs of running processes with this executable path (proc_listallpids / proc_pidpath).
std::vector<int> processes_with_path(const std::string& path);

// /sbin/shutdown of macOS; cancel by SIGTERM to the waiting shutdown processes (HOST-3).
class MacHostControl final : public HostControl {
public:
    MacHostControl(ProcessRunner& runner, EventLoop& loop, std::string program);

    void schedule(Action action, std::uint32_t delay_seconds, const std::string& message,
                  std::function<void(Status)> done) override;
    void cancel(std::function<void(Expected<bool>)> done) override;

private:
    bool terminate_scheduled();

    ProcessRunner& runner_;
    EventLoop& loop_;
    std::string program_;
};

} // namespace wolng
