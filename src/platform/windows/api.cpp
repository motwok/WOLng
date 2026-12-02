// SPDX-License-Identifier: AGPL-3.0-or-later
#include "platform/windows/api.hpp"

namespace wolng {

WinApi& win_api()
{
    static WinApi api;
    return api;
}

} // namespace wolng
