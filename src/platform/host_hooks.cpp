// SPDX-License-Identifier: AGPL-3.0-or-later
#include "platform/host_hooks.hpp"

#include <string>

namespace wolng {

void LoggingHostControl::schedule(Action action, std::uint32_t delay_seconds, const std::string& message,
                                  std::function<void(Status)> done)
{
    scheduled_ = delay_seconds > 0;
    Event e{"test_hook", Level::info, {}};
    e.add("hook", "host_" + std::string(action_name(action)))
        .add("delay", std::to_string(delay_seconds))
        .add("message", message);
    log_.write(e);
    loop_.post([done = std::move(done)] { done(ok_status()); });
}

void LoggingHostControl::cancel(std::function<void(Expected<bool>)> done)
{
    const bool was = scheduled_;
    scheduled_ = false;
    Event e{"test_hook", Level::info, {}};
    e.add("hook", "host_cancel").add("scheduled", was ? "yes" : "no");
    log_.write(e);
    loop_.post([done = std::move(done), was] { done(was); });
}

} // namespace wolng
