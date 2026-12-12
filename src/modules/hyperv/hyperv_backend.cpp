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

#include "modules/hyperv/hyperv_backend.hpp"

#include "core/text.hpp"

#if defined(_WIN32)
#include "platform/windows/api.hpp"
#endif

#include <algorithm>

namespace wolng {

namespace {

constexpr std::int64_t running = 2;
constexpr std::int64_t off = 3;
constexpr std::int64_t saved = 6;
constexpr std::int64_t paused = 32768;
constexpr std::int64_t suspended = 32769;

constexpr std::int64_t job_started = 4096;
constexpr std::int64_t job_completed = 7;

constexpr std::int64_t status_ok = 2;
constexpr std::int64_t status_degraded = 3;

// VM ids are GUIDs; anything else never reaches a WQL string.
bool valid_id(const std::string& id)
{
    return !id.empty() && std::all_of(id.begin(), id.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F') || c == '-';
    });
}

} // namespace

std::string WmiObject::text(const std::string& name) const
{
    const auto it = props.find(name);
    return it != props.end() && std::holds_alternative<std::string>(it->second) ? std::get<std::string>(it->second)
                                                                                : std::string();
}

std::optional<std::int64_t> WmiObject::number(const std::string& name) const
{
    const auto it = props.find(name);
    if (it == props.end()) {
        return std::nullopt;
    }
    if (const auto* list = std::get_if<std::vector<std::int64_t>>(&it->second)) {
        return list->empty() ? std::nullopt : std::optional<std::int64_t>(list->front());
    }
    if (!std::holds_alternative<std::int64_t>(it->second)) {
        return std::nullopt;
    }
    return std::get<std::int64_t>(it->second);
}

std::string hyperv_state_name(std::int64_t state)
{
    switch (state) {
    case running:
        return "running";
    case off:
        return "off";
    case saved:
    case suspended:
        return "saved";
    case paused:
        return "paused";
    case 10:
    case 32770:
        return "starting";
    case 32771:
        return "snapshotting";
    case 32773:
        return "saving";
    case 32774:
        return "stopping";
    case 32776:
        return "pausing";
    case 32777:
        return "resuming";
    default:
        return "state " + std::to_string(state);
    }
}

HyperVBackend::HyperVBackend(WmiConnect connect) : connect_(std::move(connect)) {}

Expected<std::vector<Machine>> HyperVBackend::list()
{
    auto session = connect_();
    if (!session) {
        return session.error();
    }
    auto& s = **session;
    // Realized settings only: snapshots have their own settings and ports (HV-2).
    const auto settings = s.query("SELECT InstanceID, VirtualSystemIdentifier FROM Msvm_VirtualSystemSettingData "
                                  "WHERE VirtualSystemType = 'Microsoft:Hyper-V:System:Realized'");
    if (!settings) {
        return settings.error();
    }
    std::map<std::string, std::string> vm_of_setting;
    for (const auto& o : *settings) {
        vm_of_setting[to_upper(o.text("InstanceID"))] = to_upper(o.text("VirtualSystemIdentifier"));
    }
    const auto systems = s.query("SELECT Name, ElementName FROM Msvm_ComputerSystem");
    if (!systems) {
        return systems.error();
    }
    std::vector<Machine> out;
    std::map<std::string, std::size_t> index;
    for (const auto& o : *systems) {
        const auto id = o.text("Name");
        const bool vm = std::any_of(vm_of_setting.begin(), vm_of_setting.end(),
                                    [&](const auto& entry) { return entry.second == to_upper(id); });
        if (vm) {
            index[to_upper(id)] = out.size();
            out.push_back(Machine{id, o.text("ElementName"), {}});
        }
    }
    for (const auto* cls : {"Msvm_SyntheticEthernetPortSettingData", "Msvm_EmulatedEthernetPortSettingData"}) {
        const auto ports = s.query(std::string("SELECT InstanceID, Address FROM ") + cls);
        if (!ports) {
            return ports.error();
        }
        for (const auto& o : *ports) {
            // InstanceID = "<settings InstanceID>\<device>".
            const auto instance = to_upper(o.text("InstanceID"));
            const auto setting = vm_of_setting.find(instance.substr(0, instance.find('\\')));
            const auto mac = parse_mac(o.text("Address"));
            if (setting == vm_of_setting.end() || !mac || !is_usable_mac(*mac) || index.count(setting->second) == 0) {
                continue;
            }
            auto& macs = out[index[setting->second]].macs;
            if (std::find(macs.begin(), macs.end(), *mac) == macs.end()) {
                macs.push_back(*mac);
            }
        }
    }
    return out;
}

Expected<WmiObject> HyperVBackend::computer_system(WmiSession& s, const std::string& id)
{
    if (!valid_id(id)) {
        return make_error("err_hyperv_vm", {id});
    }
    auto found = s.query("SELECT * FROM Msvm_ComputerSystem WHERE Name = '" + id + "'");
    if (!found) {
        return found.error();
    }
    if (found->empty()) {
        return make_error("err_hyperv_vm", {id});
    }
    return found->front();
}

Outcome HyperVBackend::finish(WmiSession& s, const std::string& method, const Expected<WmiObject>& out)
{
    if (!out) {
        return Outcome::failed(out.error());
    }
    const auto rv = out->number("ReturnValue").value_or(-1);
    if (rv == 0) {
        return Outcome{};
    }
    if (rv != job_started) {
        return Outcome::failed(make_error("err_hyperv_return", {method, std::to_string(rv)}));
    }
    const auto job = s.wait_job(out->text("Job"));
    if (!job) {
        return Outcome::failed(job.error());
    }
    if (job->number("JobState").value_or(0) == job_completed) {
        return Outcome{};
    }
    return Outcome::failed(make_error("err_hyperv_job", {method, std::to_string(job->number("ErrorCode").value_or(0)),
                                                         job->text("ErrorDescription")}));
}

Outcome HyperVBackend::perform(const Machine& machine, Action action)
{
    auto session = connect_();
    if (!session) {
        return Outcome::failed(session.error());
    }
    auto& s = **session;
    const auto vm = computer_system(s, machine.id);
    if (!vm) {
        return Outcome::failed(vm.error());
    }
    const auto state = vm->number("EnabledState").value_or(0);
    bool allowed = false;
    switch (action) {
    case Action::start:
        allowed = state == off || state == saved || state == paused || state == suspended;
        break;
    case Action::stop:
    case Action::reset:
        allowed = state == running || state == paused;
        break;
    default: // shutdown, shutdown_now, restart
        allowed = state == running;
        break;
    }
    if (!allowed) {
        return Outcome::unchanged(hyperv_state_name(state));
    }
    if (action == Action::start || action == Action::stop || action == Action::reset) {
        const std::int64_t requested = action == Action::start ? running : action == Action::stop ? off : 11;
        return finish(s, "RequestStateChange", s.call(vm->path, "RequestStateChange", {{"RequestedState", requested}}));
    }
    const auto components = s.query("SELECT * FROM Msvm_ShutdownComponent WHERE SystemName = '" + machine.id + "'");
    if (!components) {
        return Outcome::failed(components.error());
    }
    // EnabledState says the service is on; OperationalStatus whether the guest answers.
    const auto guest = components->empty() ? 0 : components->front().number("OperationalStatus").value_or(0);
    if (components->empty() || components->front().number("EnabledState").value_or(0) != running ||
        (guest != status_ok && guest != status_degraded)) {
        return Outcome::failed(make_error("err_hyperv_no_shutdown", {machine.name}), "no_shutdown_component");
    }
    const std::string method = action == Action::restart ? "InitiateReboot" : "InitiateShutdown";
    return finish(s, method,
                  s.call(components->front().path, method, {{"Force", true}, {"Reason", std::string("WOLng")}}));
}

Expected<std::string> HyperVBackend::state(const Machine& machine)
{
    auto session = connect_();
    if (!session) {
        return session.error();
    }
    const auto vm = computer_system(**session, machine.id);
    if (!vm) {
        return vm.error();
    }
    return hyperv_state_name(vm->number("EnabledState").value_or(0));
}

#if defined(_WIN32)
Expected<std::unique_ptr<WmiSession>> connect_hyperv()
{
    // Without these groups WMI hides all VMs instead of failing.
    auto& api = win_api();
    bool member = false;
    for (const auto type : {WinBuiltinAdministratorsSid, WinBuiltinHyperVAdminsSid}) {
        BYTE sid[SECURITY_MAX_SID_SIZE];
        DWORD size = sizeof(sid);
        BOOL is = FALSE;
        if (api.CreateWellKnownSid(type, nullptr, sid, &size) && api.CheckTokenMembership(nullptr, sid, &is) && is) {
            member = true;
        }
    }
    if (!member) {
        return make_error("err_hyperv_access");
    }
    return connect_wmi();
}

std::unique_ptr<Module> make_hyperv_module(ModuleHost& host)
{
    return std::make_unique<MachineModule>(
        "hyperv", host,
        [&host](const ServiceConfig& c) -> std::shared_ptr<MachinePlatform> {
            if (!c.hyperv_enabled.value_or(true)) {
                return nullptr;
            }
            return native_platform("hyperv", c.hyperv_enabled, c.hyperv_timeout,
                                   std::make_shared<HyperVBackend>(connect_hyperv), host);
        },
        [](const ServiceConfig& c) {
            return std::to_string(c.hyperv_enabled ? *c.hyperv_enabled : 2) + "|" + std::to_string(c.hyperv_timeout);
        });
}
#endif

} // namespace wolng
