// SPDX-License-Identifier: AGPL-3.0-or-later
#include "platform/posix/api.hpp"
#include "platform/platform.hpp"

namespace wolng {

bool is_admin()
{
    return posix_api().geteuid() == 0;
}

std::string host_name()
{
    char buffer[256] = {};
    if (posix_api().gethostname(buffer, sizeof buffer - 1) != 0) {
        return "localhost";
    }
    return buffer;
}

} // namespace wolng
