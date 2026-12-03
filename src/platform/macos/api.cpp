// SPDX-License-Identifier: AGPL-3.0-or-later
#include "platform/macos/api.hpp"

namespace wolng {

MacApi& mac_api()
{
    static MacApi api;
    return api;
}

} // namespace wolng
