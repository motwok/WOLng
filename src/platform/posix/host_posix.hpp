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

namespace wolng {

// "+<minutes>" rounded up, or "now" (HOST-3).
std::string shutdown_when(std::uint32_t delay_seconds);

// Status of a finished shutdown command (HOST-4).
Status process_status(const std::string& program, const ProcessResult& r);

// shutdown(8) of Linux: a new shutdown replaces a scheduled one; cancel with -c only while the
// systemd marker file exists.
class LinuxHostControl final : public HostControl {
public:
    LinuxHostControl(ProcessRunner& runner, EventLoop& loop, std::string shutdown_program,
                     std::string scheduled_marker);

    void schedule(Action action, std::uint32_t delay_seconds, const std::string& message,
                  std::function<void(Status)> done) override;
    void cancel(std::function<void(Expected<bool>)> done) override;

private:
    ProcessRunner& runner_;
    EventLoop& loop_;
    std::string program_;
    std::string marker_;
};

} // namespace wolng
