// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "platform/platform.hpp"

namespace wolng {

// InitiateShutdownW / AbortSystemShutdownW with SeShutdownPrivilege (HOST-3, E-38).
class WindowsHostControl final : public HostControl {
public:
    explicit WindowsHostControl(EventLoop& loop) : loop_(loop) {}

    void schedule(Action action, std::uint32_t delay_seconds, const std::string& message,
                  std::function<void(Status)> done) override;
    void cancel(std::function<void(Expected<bool>)> done) override;

private:
    EventLoop& loop_;
};

// Enables SeShutdownPrivilege for the process token.
Status enable_shutdown_privilege();

} // namespace wolng
