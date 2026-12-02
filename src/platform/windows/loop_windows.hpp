// SPDX-License-Identifier: AGPL-3.0-or-later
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
