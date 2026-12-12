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

#include "modules/libvirt/libvirt_api.hpp"
#include "sdk/machines.hpp"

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

// The module libvirt (spec 13a).
std::unique_ptr<Module> make_libvirt_module(ModuleHost& host);

} // namespace wolng
