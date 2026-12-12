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

#include "platform/console.hpp"

#include "core/secret.hpp"
#include "platform/posix/api.hpp"
#include "platform/posix/file_store.hpp"

#include <cerrno>
#include <cstdlib>

namespace wolng {

void init_console() {}

std::vector<std::string> command_line_args(int argc, char** argv)
{
    return std::vector<std::string>(argv + 1, argv + argc);
}

std::string default_sender_config()
{
    const char* home = std::getenv("HOME");
    const std::string base = home != nullptr ? home : ".";
#if defined(__APPLE__)
    return base + "/Library/Application Support/WOLng/wolng.conf";
#else
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    return (xdg != nullptr && xdg[0] == '/' ? std::string(xdg) : base + "/.config") + "/wolng/wolng.conf";
#endif
}

Expected<std::string> read_private_file(const std::string& path)
{
    auto& api = posix_api();
    const int fd = api.open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        if (errno == ENOENT) {
            return std::string();
        }
        return make_error("err_file", {"open", path, errno_text(errno)});
    }
    struct stat st{};
    const bool ok =
        api.fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == api.geteuid() && (st.st_mode & 077) == 0;
    api.close(fd);
    if (!ok) {
        return make_error("err_insecure_file", {path, "chmod 600 \"" + path + "\""});
    }
    return read_text_file(path);
}

Status write_private_file(const std::string& path, const std::string& content)
{
    auto& api = posix_api();
    for (std::size_t pos = path.find('/', 1); pos != std::string::npos; pos = path.find('/', pos + 1)) {
        const auto dir = path.substr(0, pos);
        if (api.mkdir(dir.c_str(), 0700) != 0 && errno != EEXIST) {
            return make_error("err_file", {"mkdir", dir, errno_text(errno)});
        }
    }
    return write_file_atomic(path, content, 0600);
}

} // namespace wolng
