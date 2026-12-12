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
#include "platform/windows/api.hpp"

#include <functional>

namespace wolng {

// An overlapped operation completed through the loop's completion port.
struct IoOperation {
    OVERLAPPED overlapped{};
    std::function<void(DWORD bytes)> done;
};

// Event loop on an I/O completion port (NET-6).
class WinLoop : public EventLoop {
public:
    // Associates a handle; completions of IoOperation objects call their done().
    virtual Status associate(HANDLE handle) = 0;
};

} // namespace wolng
