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

#pragma once

#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <grp.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <pwd.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <string>

#include "platform/api_pointer.hpp"

namespace wolng {

// POSIX functions shared by Linux and macOS; tests replace entries to reach error paths.
struct PosixApi {
    WOLNG_API_FN(socket);
    WOLNG_API_FN(bind);
    WOLNG_API_FN(connect);
    WOLNG_API_FN(setsockopt);
    WOLNG_API_FN(getsockname);
    WOLNG_API_FN(recvmsg);
    WOLNG_API_FN(sendto);
    WOLNG_API_FN(close);
    WOLNG_API_FN(open);
    WOLNG_API_FN(read);
    WOLNG_API_FN(write);
    WOLNG_API_FN(fstat);
    WOLNG_API_FN(lstat);
    WOLNG_API_FN(fsync);
    WOLNG_API_FN(rename);
    WOLNG_API_FN(unlink);
    WOLNG_API_FN(mkdir);
    WOLNG_API_FN(geteuid);
    WOLNG_API_FN(gethostname);
    WOLNG_API_FN(getaddrinfo);
    WOLNG_API_FN(freeaddrinfo);
    WOLNG_API_FN(getifaddrs);
    WOLNG_API_FN(freeifaddrs);
    WOLNG_API_FN(if_nametoindex);
    WOLNG_API_FN(pipe);
    WOLNG_API_FN(fcntl);
    WOLNG_API_FN(posix_spawn);
    WOLNG_API_FN(posix_spawnp);
    WOLNG_API_FN(kill);
    WOLNG_API_FN(signal);
    WOLNG_API_FN(sigprocmask);
    WOLNG_API_FN(waitpid);
    WOLNG_API_FN(fork);
    WOLNG_API_FN(execve);
    WOLNG_API_FN(dup2);
    WOLNG_API_FN(setgroups);
    WOLNG_API_FN(setgid);
    WOLNG_API_FN(setuid);
    // Explicit type: clang makes noreturn part of the type of _exit.
    void (*_exit)(int) = &::_exit;
    WOLNG_API_FN(getpwnam_r);
    WOLNG_API_FN(getgrouplist);
    WOLNG_API_FN(access);
    WOLNG_API_FN(opendir);
    WOLNG_API_FN(readdir);
    WOLNG_API_FN(closedir);
    WOLNG_API_FN(dlopen);
    WOLNG_API_FN(dlsym);
};

PosixApi& posix_api();

// strerror for the given errno value.
std::string errno_text(int error);

} // namespace wolng
