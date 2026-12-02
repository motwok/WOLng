// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <string>

namespace wolng {

// POSIX functions shared by Linux and macOS; tests replace entries to reach error paths.
struct PosixApi {
    decltype(&::socket) socket = &::socket;
    decltype(&::bind) bind = &::bind;
    decltype(&::setsockopt) setsockopt = &::setsockopt;
    decltype(&::getsockname) getsockname = &::getsockname;
    decltype(&::recvmsg) recvmsg = &::recvmsg;
    decltype(&::sendto) sendto = &::sendto;
    decltype(&::close) close = &::close;
    decltype(&::open) open = &::open;
    decltype(&::read) read = &::read;
    decltype(&::write) write = &::write;
    decltype(&::fstat) fstat = &::fstat;
    decltype(&::lstat) lstat = &::lstat;
    decltype(&::fsync) fsync = &::fsync;
    decltype(&::rename) rename = &::rename;
    decltype(&::unlink) unlink = &::unlink;
    decltype(&::mkdir) mkdir = &::mkdir;
    decltype(&::geteuid) geteuid = &::geteuid;
    decltype(&::gethostname) gethostname = &::gethostname;
    decltype(&::getaddrinfo) getaddrinfo = &::getaddrinfo;
    decltype(&::getifaddrs) getifaddrs = &::getifaddrs;
    decltype(&::if_nametoindex) if_nametoindex = &::if_nametoindex;
    decltype(&::pipe) pipe = &::pipe;
    decltype(&::fcntl) fcntl = &::fcntl;
    decltype(&::posix_spawn) posix_spawn = &::posix_spawn;
    decltype(&::posix_spawnp) posix_spawnp = &::posix_spawnp;
    decltype(&::kill) kill = &::kill;
    decltype(&::waitpid) waitpid = &::waitpid;
};

PosixApi& posix_api();

// strerror for the given errno value.
std::string errno_text(int error);

} // namespace wolng
