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
