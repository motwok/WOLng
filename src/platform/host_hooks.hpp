// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "platform/platform.hpp"

namespace wolng {

// WOLNG_TEST_HOOKS builds: host shutdown and cancel are logged, not executed (TST-2).
class LoggingHostControl final : public HostControl {
public:
    LoggingHostControl(EventLoop& loop, Logger& log) : loop_(loop), log_(log) {}

    void schedule(Action action, std::uint32_t delay_seconds, const std::string& message,
                  std::function<void(Status)> done) override;
    void cancel(std::function<void(Expected<bool>)> done) override;

private:
    EventLoop& loop_;
    Logger& log_;
    bool scheduled_ = false;
};

} // namespace wolng
