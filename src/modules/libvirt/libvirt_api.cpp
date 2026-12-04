// SPDX-License-Identifier: AGPL-3.0-or-later
#include "modules/libvirt/libvirt_api.hpp"

namespace wolng {

DlApi& dl_api()
{
    static DlApi api;
    return api;
}

namespace {

template <class F> bool resolve(void* lib, const char* name, F& into, std::string& missing)
{
    into = reinterpret_cast<F>(dl_api().dlsym(lib, name));
    if (into == nullptr && missing.empty()) {
        missing = name;
    }
    return into != nullptr;
}

} // namespace

Expected<LibvirtApi> load_libvirt()
{
    auto& dl = dl_api();
    void* lib = dl.dlopen("libvirt.so.0", RTLD_NOW | RTLD_LOCAL);
    if (lib == nullptr) {
        const char* text = dl.dlerror();
        return make_error("err_libvirt_missing", {text != nullptr ? text : "libvirt.so.0"});
    }
    LibvirtApi api;
    std::string missing;
    resolve(lib, "virConnectOpen", api.connect_open, missing);
    resolve(lib, "virConnectClose", api.connect_close, missing);
    resolve(lib, "virConnectRef", api.connect_ref, missing);
    resolve(lib, "virConnectGetLibVersion", api.get_lib_version, missing);
    resolve(lib, "virConnectIsAlive", api.is_alive, missing);
    resolve(lib, "virConnectListAllDomains", api.list_all_domains, missing);
    resolve(lib, "virDomainLookupByUUIDString", api.lookup_by_uuid, missing);
    resolve(lib, "virDomainFree", api.domain_free, missing);
    resolve(lib, "virDomainGetUUIDString", api.get_uuid, missing);
    resolve(lib, "virDomainGetName", api.get_name, missing);
    resolve(lib, "virDomainGetXMLDesc", api.get_xml, missing);
    resolve(lib, "virDomainGetState", api.get_state, missing);
    resolve(lib, "virDomainCreate", api.create, missing);
    resolve(lib, "virDomainShutdown", api.shutdown, missing);
    resolve(lib, "virDomainDestroy", api.destroy, missing);
    resolve(lib, "virDomainReset", api.reset, missing);
    resolve(lib, "virDomainReboot", api.reboot, missing);
    resolve(lib, "virGetLastError", api.last_error, missing);
    if (!missing.empty()) {
        return make_error("err_libvirt_symbol", {missing});
    }
    return api;
}

} // namespace wolng
