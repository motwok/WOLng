// SPDX-License-Identifier: AGPL-3.0-or-later
#include "platform/posix/api.hpp"

#include <cstring>
#include <string>

namespace wolng {

PosixApi& posix_api()
{
    static PosixApi api;
    return api;
}

std::string errno_text(int error)
{
    return std::strerror(error);
}

} // namespace wolng
