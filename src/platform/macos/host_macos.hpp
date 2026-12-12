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
