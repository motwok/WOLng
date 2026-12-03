// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "libvirt/libvirt_api.hpp"
#include "machines/platforms.hpp"

#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace wolng {

// MACs of the <interface> elements of a domain XML (LV-3).
std::vector<Mac> domain_xml_macs(std::string_view xml);

// virDomainState as text (LV-5).
std::string libvirt_state_name(int state);

// libvirt over its C API (spec 13a); thread-safe, the connection stays open.
class LibvirtBackend final : public NativeBackend {
public:
    LibvirtBackend(std::function<Expected<LibvirtApi>()> loader, std::string uri);
    ~LibvirtBackend() override;

    Expected<std::vector<Machine>> list() override;
    Outcome perform(const Machine& machine, Action action) override;
    Expected<std::string> state(const Machine& machine) override;

private:
    class Conn;

    Expected<Conn> connection();
    Error last_error(const char* function) const;
    // After a failed call: a dead connection is closed and opened again by the next call (LV-2).
    void check_alive(const Conn& conn);

    std::function<Expected<LibvirtApi>()> loader_;
    std::string uri_;
    std::mutex mutex_;
    std::optional<LibvirtApi> api_;
    virConnectPtr conn_ = nullptr;
};

// The libvirt platform unless switched off (MACH-1, LV-1).
PlatformList libvirt_platforms(const ServiceConfig& config, const PlatformDeps& deps);

} // namespace wolng
