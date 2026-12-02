// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <CommonCrypto/CommonHMAC.h>
#include <Security/SecRandom.h>
#include <libproc.h>
#include <sys/event.h>
#include <sys/types.h>

namespace wolng {

// macOS functions used by the platform layer; tests replace entries to reach error paths.
struct MacApi {
    decltype(&::kqueue) kqueue = &::kqueue;
    decltype(&::kevent) kevent = &::kevent;
    decltype(&::SecRandomCopyBytes) SecRandomCopyBytes = &::SecRandomCopyBytes;
    decltype(&::proc_listallpids) proc_listallpids = &::proc_listallpids;
    decltype(&::proc_pidpath) proc_pidpath = &::proc_pidpath;
};

MacApi& mac_api();

} // namespace wolng
