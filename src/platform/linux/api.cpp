// SPDX-License-Identifier: AGPL-3.0-or-later
#include "platform/linux/api.hpp"

namespace wolng {

LinuxApi& linux_api()
{
    static LinuxApi api;
    return api;
}

} // namespace wolng
