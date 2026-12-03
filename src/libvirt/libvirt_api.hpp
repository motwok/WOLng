// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "core/expected.hpp"
#include "platform/api_pointer.hpp"

#include <dlfcn.h>
#include <libvirt/libvirt.h>
#include <libvirt/virterror.h>

namespace wolng {

// dlopen and friends; tests replace entries to reach error paths.
struct DlApi {
    WOLNG_API_FN(dlopen);
    WOLNG_API_FN(dlsym);
    WOLNG_API_FN(dlerror);
};

DlApi& dl_api();

// Functions of libvirt.so.0 (LV-1); all exist since libvirt 0.9.13.
struct LibvirtApi {
    decltype(&::virConnectOpen) connect_open = nullptr;
    decltype(&::virConnectClose) connect_close = nullptr;
    decltype(&::virConnectRef) connect_ref = nullptr;
    decltype(&::virConnectGetLibVersion) get_lib_version = nullptr;
    decltype(&::virConnectIsAlive) is_alive = nullptr;
    decltype(&::virConnectListAllDomains) list_all_domains = nullptr;
    decltype(&::virDomainLookupByUUIDString) lookup_by_uuid = nullptr;
    decltype(&::virDomainFree) domain_free = nullptr;
    decltype(&::virDomainGetUUIDString) get_uuid = nullptr;
    decltype(&::virDomainGetName) get_name = nullptr;
    decltype(&::virDomainGetXMLDesc) get_xml = nullptr;
    decltype(&::virDomainGetState) get_state = nullptr;
    decltype(&::virDomainCreate) create = nullptr;
    decltype(&::virDomainShutdown) shutdown = nullptr;
    decltype(&::virDomainDestroy) destroy = nullptr;
    decltype(&::virDomainReset) reset = nullptr;
    decltype(&::virDomainReboot) reboot = nullptr;
    decltype(&::virGetLastError) last_error = nullptr;
};

// Loads libvirt.so.0 (LV-1); the library stays loaded.
Expected<LibvirtApi> load_libvirt();

} // namespace wolng
