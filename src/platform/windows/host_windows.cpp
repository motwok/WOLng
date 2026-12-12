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

#include "platform/windows/host_windows.hpp"

#include "platform/windows/api.hpp"

namespace wolng {

namespace {

Error shutdown_error(const char* what, DWORD error)
{
    return make_error("err_system", {what, win_error_text(error)});
}

} // namespace

Status enable_shutdown_privilege()
{
    auto& api = win_api();
    HANDLE token = nullptr;
    if (!api.OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        return shutdown_error("OpenProcessToken", GetLastError());
    }
    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    bool ok = api.LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid) &&
              api.AdjustTokenPrivileges(token, FALSE, &tp, 0, nullptr, nullptr) && GetLastError() == ERROR_SUCCESS;
    const DWORD error = GetLastError();
    CloseHandle(token);
    return ok ? ok_status() : Status(shutdown_error("AdjustTokenPrivileges", error));
}

void WindowsHostControl::schedule(Action action, std::uint32_t delay_seconds, const std::string& message,
                                  std::function<void(Status)> done)
{
    auto st = enable_shutdown_privilege();
    if (st) {
        auto& api = win_api();
        auto text = to_wide(message);
        const DWORD flags = (action == Action::restart ? SHUTDOWN_RESTART : SHUTDOWN_POWEROFF) | SHUTDOWN_FORCE_OTHERS;
        const DWORD reason = SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_FLAG_PLANNED;
        DWORD rc = api.InitiateShutdownW(nullptr, text.data(), delay_seconds, flags, reason);
        if (rc == ERROR_SHUTDOWN_IS_SCHEDULED || rc == ERROR_SHUTDOWN_IN_PROGRESS) {
            // A new shutdown replaces the scheduled one (WAIT-2).
            api.AbortSystemShutdownW(nullptr);
            rc = api.InitiateShutdownW(nullptr, text.data(), delay_seconds, flags, reason);
        }
        if (rc != ERROR_SUCCESS) {
            st = shutdown_error("InitiateShutdown", rc);
        }
    }
    loop_.post([st, done = std::move(done)] { done(st); });
}

void WindowsHostControl::cancel(std::function<void(Expected<bool>)> done)
{
    Expected<bool> result = false;
    auto st = enable_shutdown_privilege();
    if (!st) {
        result = st.error();
    } else if (win_api().AbortSystemShutdownW(nullptr)) {
        result = true;
    } else if (const DWORD error = GetLastError(); error != ERROR_NO_SHUTDOWN_IN_PROGRESS) {
        result = shutdown_error("AbortSystemShutdown", error);
    }
    loop_.post([result, done = std::move(done)] { done(result); });
}

} // namespace wolng
