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

#include <openssl/evp.h>
#include <pthread.h>
#include <signal.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <sys/random.h>
#include <sys/signalfd.h>
#include <sys/syscall.h>
#include <sys/timerfd.h>
#include <unistd.h>

#include "platform/api_pointer.hpp"

namespace wolng {

// Linux functions used by the platform layer; tests replace entries to reach error paths.
struct LinuxApi {
    WOLNG_API_FN(EVP_MAC_fetch);
    WOLNG_API_FN(EVP_MAC_free);
    WOLNG_API_FN(EVP_MAC_CTX_new);
    WOLNG_API_FN(EVP_MAC_CTX_free);
    WOLNG_API_FN(EVP_MAC_init);
    WOLNG_API_FN(EVP_MAC_update);
    WOLNG_API_FN(EVP_MAC_final);
    WOLNG_API_FN(getrandom);
    WOLNG_API_FN(epoll_create1);
    WOLNG_API_FN(epoll_ctl);
    WOLNG_API_FN(epoll_wait);
    WOLNG_API_FN(eventfd);
    WOLNG_API_FN(timerfd_create);
    WOLNG_API_FN(timerfd_settime);
    WOLNG_API_FN(inotify_init1);
    WOLNG_API_FN(inotify_add_watch);
    WOLNG_API_FN(signalfd);
    WOLNG_API_FN(pthread_sigmask);
    int (*pidfd_open)(pid_t pid, unsigned int flags) = [](pid_t pid, unsigned int flags) {
        return static_cast<int>(::syscall(SYS_pidfd_open, pid, flags));
    };
};

LinuxApi& linux_api();

} // namespace wolng
