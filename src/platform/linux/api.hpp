// SPDX-License-Identifier: AGPL-3.0-or-later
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

namespace wolng {

// Linux functions used by the platform layer; tests replace entries to reach error paths.
struct LinuxApi {
    decltype(&::EVP_MAC_fetch) EVP_MAC_fetch = &::EVP_MAC_fetch;
    decltype(&::EVP_MAC_free) EVP_MAC_free = &::EVP_MAC_free;
    decltype(&::EVP_MAC_CTX_new) EVP_MAC_CTX_new = &::EVP_MAC_CTX_new;
    decltype(&::EVP_MAC_CTX_free) EVP_MAC_CTX_free = &::EVP_MAC_CTX_free;
    decltype(&::EVP_MAC_init) EVP_MAC_init = &::EVP_MAC_init;
    decltype(&::EVP_MAC_update) EVP_MAC_update = &::EVP_MAC_update;
    decltype(&::EVP_MAC_final) EVP_MAC_final = &::EVP_MAC_final;
    decltype(&::getrandom) getrandom = &::getrandom;
    decltype(&::epoll_create1) epoll_create1 = &::epoll_create1;
    decltype(&::epoll_ctl) epoll_ctl = &::epoll_ctl;
    decltype(&::epoll_wait) epoll_wait = &::epoll_wait;
    decltype(&::eventfd) eventfd = &::eventfd;
    decltype(&::timerfd_create) timerfd_create = &::timerfd_create;
    decltype(&::timerfd_settime) timerfd_settime = &::timerfd_settime;
    decltype(&::inotify_init1) inotify_init1 = &::inotify_init1;
    decltype(&::inotify_add_watch) inotify_add_watch = &::inotify_add_watch;
    decltype(&::signalfd) signalfd = &::signalfd;
    decltype(&::pthread_sigmask) pthread_sigmask = &::pthread_sigmask;
    int (*pidfd_open)(pid_t pid, unsigned int flags) = [](pid_t pid, unsigned int flags) {
        return static_cast<int>(::syscall(SYS_pidfd_open, pid, flags));
    };
};

LinuxApi& linux_api();

} // namespace wolng
