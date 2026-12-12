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
