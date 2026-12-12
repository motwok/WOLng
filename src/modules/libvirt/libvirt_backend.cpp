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

#include "modules/libvirt/libvirt_backend.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace wolng {

namespace {

constexpr unsigned long min_version = 8000000; // 8.0.0

std::string version_text(unsigned long v)
{
    return std::to_string(v / 1000000) + "." + std::to_string(v / 1000 % 1000) + "." + std::to_string(v % 1000);
}

// Value of attribute `name` inside one tag.
std::string_view attribute(std::string_view tag, std::string_view name)
{
    for (std::size_t at = tag.find(name); at != std::string_view::npos; at = tag.find(name, at + 1)) {
        auto pos = at + name.size();
        const bool word_start = at > 0 && (tag[at - 1] == ' ' || tag[at - 1] == '\t' || tag[at - 1] == '\n');
        if (!word_start || pos >= tag.size() || tag[pos] != '=' || pos + 1 >= tag.size()) {
            continue;
        }
        const char quote = tag[pos + 1];
        const auto end = tag.find(quote, pos + 2);
        if ((quote == '\'' || quote == '"') && end != std::string_view::npos) {
            return tag.substr(pos + 2, end - pos - 2);
        }
    }
    return {};
}

class Domain {
public:
    Domain(const LibvirtApi& api, virDomainPtr ptr) : api_(api), ptr_(ptr) {}
    Domain(const Domain&) = delete;
    Domain& operator=(const Domain&) = delete;
    ~Domain()
    {
        if (ptr_ != nullptr) {
            api_.domain_free(ptr_);
        }
    }
    virDomainPtr get() const { return ptr_; }

private:
    const LibvirtApi& api_;
    virDomainPtr ptr_;
};

} // namespace

std::vector<Mac> domain_xml_macs(std::string_view xml)
{
    std::vector<Mac> out;
    for (std::size_t at = xml.find("<interface"); at != std::string_view::npos; at = xml.find("<interface", at + 1)) {
        const auto end = xml.find("</interface>", at);
        const auto block = xml.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at);
        const auto mac_at = block.find("<mac ");
        if (mac_at == std::string_view::npos) {
            continue;
        }
        const auto tag_end = block.find('>', mac_at);
        const auto mac = parse_mac(attribute(block.substr(mac_at, tag_end - mac_at), "address"));
        if (mac && is_usable_mac(*mac) && std::find(out.begin(), out.end(), *mac) == out.end()) {
            out.push_back(*mac);
        }
    }
    return out;
}

std::string libvirt_state_name(int state)
{
    switch (state) {
    case VIR_DOMAIN_RUNNING:
        return "running";
    case VIR_DOMAIN_BLOCKED:
        return "blocked";
    case VIR_DOMAIN_PAUSED:
        return "paused";
    case VIR_DOMAIN_SHUTDOWN:
        return "in shutdown";
    case VIR_DOMAIN_SHUTOFF:
        return "shutoff";
    case VIR_DOMAIN_CRASHED:
        return "crashed";
    case VIR_DOMAIN_PMSUSPENDED:
        return "pmsuspended";
    default:
        return "nostate";
    }
}

// A reference on the shared connection for one call.
class LibvirtBackend::Conn {
public:
    Conn(const LibvirtApi& api, virConnectPtr ptr) : api_(&api), ptr_(ptr) {}
    Conn(Conn&& other) noexcept : api_(other.api_), ptr_(std::exchange(other.ptr_, nullptr)) {}
    Conn& operator=(Conn&&) = delete;
    ~Conn()
    {
        if (ptr_ != nullptr) {
            api_->connect_close(ptr_);
        }
    }
    const LibvirtApi& api() const { return *api_; }
    virConnectPtr get() const { return ptr_; }

private:
    const LibvirtApi* api_;
    virConnectPtr ptr_;
};

LibvirtBackend::LibvirtBackend(std::function<Expected<LibvirtApi>()> loader, std::string uri)
    : loader_(std::move(loader)), uri_(std::move(uri))
{
}

LibvirtBackend::~LibvirtBackend()
{
    if (conn_ != nullptr) {
        api_->connect_close(conn_);
    }
}

Error LibvirtBackend::last_error(const char* function) const
{
    const virError* e = api_->last_error();
    return make_error("err_libvirt", {function, e != nullptr && e->message != nullptr ? e->message : "-"});
}

Expected<LibvirtBackend::Conn> LibvirtBackend::connection()
{
    std::lock_guard lock(mutex_);
    if (!api_) {
        auto api = loader_();
        if (!api) {
            return api.error();
        }
        api_ = *api;
    }
    if (conn_ == nullptr) {
        virConnectPtr c = api_->connect_open(uri_.c_str());
        if (c == nullptr) {
            return last_error("virConnectOpen");
        }
        unsigned long version = 0;
        if (api_->get_lib_version(c, &version) < 0 || version < min_version) {
            api_->connect_close(c);
            return make_error("err_libvirt_version", {version_text(version), version_text(min_version)});
        }
        conn_ = c;
    }
    api_->connect_ref(conn_);
    return Conn(*api_, conn_);
}

void LibvirtBackend::check_alive(const Conn& conn)
{
    std::lock_guard lock(mutex_);
    if (conn_ == conn.get() && api_->is_alive(conn_) != 1) {
        api_->connect_close(conn_);
        conn_ = nullptr;
    }
}

Expected<std::vector<Machine>> LibvirtBackend::list()
{
    auto c = connection();
    if (!c) {
        return c.error();
    }
    const auto& api = c->api();
    virDomainPtr* domains = nullptr;
    const int n = api.list_all_domains(c->get(), &domains, 0);
    if (n < 0) {
        auto e = last_error("virConnectListAllDomains");
        check_alive(*c);
        return e;
    }
    std::vector<Machine> out;
    for (int i = 0; i < n; ++i) {
        const Domain d(api, domains[i]);
        char uuid[VIR_UUID_STRING_BUFLEN] = {};
        if (api.get_uuid(d.get(), uuid) != 0) {
            continue;
        }
        const char* name = api.get_name(d.get());
        char* xml = api.get_xml(d.get(), 0);
        Machine m{uuid, name != nullptr ? name : uuid, xml != nullptr ? domain_xml_macs(xml) : std::vector<Mac>{}};
        std::free(xml);
        out.push_back(std::move(m));
    }
    std::free(domains);
    return out;
}

Outcome LibvirtBackend::perform(const Machine& machine, Action action)
{
    auto c = connection();
    if (!c) {
        return Outcome::failed(c.error());
    }
    const auto& api = c->api();
    const Domain d(api, api.lookup_by_uuid(c->get(), machine.id.c_str()));
    int state = 0;
    int reason = 0;
    if (d.get() == nullptr || api.get_state(d.get(), &state, &reason, 0) < 0) {
        auto e = last_error(d.get() == nullptr ? "virDomainLookupByUUIDString" : "virDomainGetState");
        check_alive(*c);
        return Outcome::failed(e);
    }
    bool allowed = false;
    const char* function = nullptr;
    int rc = 0;
    switch (action) {
    case Action::start:
        allowed = state == VIR_DOMAIN_SHUTOFF || state == VIR_DOMAIN_CRASHED;
        function = "virDomainCreate";
        rc = allowed ? api.create(d.get()) : 0;
        break;
    case Action::stop:
        allowed = state != VIR_DOMAIN_SHUTOFF;
        function = "virDomainDestroy";
        rc = allowed ? api.destroy(d.get()) : 0;
        break;
    case Action::reset:
        allowed = state == VIR_DOMAIN_RUNNING || state == VIR_DOMAIN_BLOCKED || state == VIR_DOMAIN_PAUSED;
        function = "virDomainReset";
        rc = allowed ? api.reset(d.get(), 0) : 0;
        break;
    case Action::restart:
        allowed = state == VIR_DOMAIN_RUNNING;
        function = "virDomainReboot";
        rc = allowed ? api.reboot(d.get(), 0) : 0;
        break;
    default: // shutdown, shutdown_now
        allowed = state == VIR_DOMAIN_RUNNING;
        function = "virDomainShutdown";
        rc = allowed ? api.shutdown(d.get()) : 0;
        break;
    }
    if (!allowed) {
        return Outcome::unchanged(libvirt_state_name(state));
    }
    if (rc < 0) {
        auto e = last_error(function);
        check_alive(*c);
        return Outcome::failed(e);
    }
    return Outcome{};
}

Expected<std::string> LibvirtBackend::state(const Machine& machine)
{
    auto c = connection();
    if (!c) {
        return c.error();
    }
    const auto& api = c->api();
    const Domain d(api, api.lookup_by_uuid(c->get(), machine.id.c_str()));
    int state = 0;
    int reason = 0;
    if (d.get() == nullptr || api.get_state(d.get(), &state, &reason, 0) < 0) {
        auto e = last_error(d.get() == nullptr ? "virDomainLookupByUUIDString" : "virDomainGetState");
        check_alive(*c);
        return e;
    }
    return libvirt_state_name(state);
}

std::unique_ptr<Module> make_libvirt_module(ModuleHost& host)
{
    return std::make_unique<MachineModule>(
        "libvirt", host,
        [&host](const ServiceConfig& c) -> std::shared_ptr<MachinePlatform> {
            if (!c.libvirt_enabled.value_or(true)) {
                return nullptr;
            }
            return native_platform("libvirt", c.libvirt_enabled, c.libvirt_timeout,
                                   std::make_shared<LibvirtBackend>(load_libvirt, c.libvirt_uri), host);
        },
        [](const ServiceConfig& c) {
            return std::to_string(c.libvirt_enabled ? *c.libvirt_enabled : 2) + "|" + c.libvirt_uri + "|" +
                   std::to_string(c.libvirt_timeout);
        });
}

} // namespace wolng
