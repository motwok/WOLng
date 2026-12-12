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

#include <functional>
#include <string>
#include <vector>

namespace wolng {

// Event loop with the watches the POSIX code needs (epoll on Linux, kqueue on macOS).
class PosixLoop : public EventLoop {
public:
    virtual Status watch_fd(int fd, std::function<void()> readable) = 0;
    virtual void unwatch_fd(int fd) = 0;
    // Calls on_exit once the process has ended (pidfd / EVFILT_PROC); reaping is up to the caller.
    virtual Status watch_exit(int pid, std::function<void()> on_exit) = 0;
    // Changes of entries in a directory (inotify / EVFILT_VNODE).
    virtual Status watch_directory(const std::string& path, std::function<void()> on_change) = 0;
    // Blocks the signals for the process and delivers them on the loop thread (signalfd / EVFILT_SIGNAL).
    virtual Status watch_signals(const std::vector<int>& signals, std::function<void(int)> on_signal) = 0;
};

} // namespace wolng
