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

#include "modules/host/host_module.hpp"

namespace wolng {

HostModule::HostModule(ModuleHost& host, HostControl& control, std::function<std::string()> host_name)
    : host_(host), control_(control), host_name_(std::move(host_name))
{
}

HostModule::HostModule(ModuleHost& host, std::unique_ptr<HostControl> control, std::function<std::string()> host_name)
    : host_(host), owned_(std::move(control)), control_(*owned_), host_name_(std::move(host_name))
{
}

void HostModule::configure(const ServiceConfig& config)
{
    config_ = config;
}

std::set<Mac> HostModule::macs() const
{
    if (!config_.host_macs.empty()) {
        return {config_.host_macs.begin(), config_.host_macs.end()};
    }
    std::set<Mac> out;
    for (const auto& nic : host_.interfaces()) {
        if (!nic.loopback && nic.mac && is_usable_mac(*nic.mac)) {
            out.insert(*nic.mac);
        }
    }
    return out;
}

Target HostModule::target() const
{
    const auto list = macs();
    return Target{"host", host_name_(), {list.begin(), list.end()}};
}

std::optional<Claim> HostModule::claims(const Mac& mac)
{
    if (!config_.host_enabled || macs().count(mac) == 0) {
        return std::nullopt;
    }
    return Claim{target(), false};
}

void HostModule::ask(const Mac& mac, std::function<void(std::optional<Claim>)> done)
{
    done(claims(mac));
}

bool HostModule::supports(const Target&, Action action, bool with_totp) const
{
    return action == Action::shutdown || action == Action::restart || action == Action::shutdown_now ||
           (action == Action::start && with_totp);
}

void HostModule::perform(const Target&, const Mac&, const Request& request, std::function<void(Outcome)> done)
{
    if (request.action == Action::start) {
        control_.cancel([done = std::move(done)](Expected<bool> r) {
            if (!r) {
                done(Outcome::failed(r.error()));
                return;
            }
            done(*r ? Outcome::canceled() : Outcome::unchanged({}));
        });
        return;
    }
    const auto os_action = request.action == Action::restart ? Action::restart : Action::shutdown;
    const auto message =
        render(host_.translator(), os_action == Action::restart ? "msg_host_restart" : "msg_host_shutdown",
               {format_ip(request.source)});
    control_.schedule(os_action, static_cast<std::uint32_t>(request.delay.count()), message,
                      [done = std::move(done)](Status st) { done(st ? Outcome{} : Outcome::failed(st.error())); });
}

void HostModule::list(std::function<void(Expected<std::vector<Target>>)> done)
{
    done(std::vector<Target>{target()});
}

void HostModule::state(const Target&, std::function<void(Expected<std::string>)> done)
{
    done(std::string("-"));
}

std::unique_ptr<Module> make_host_module(ModuleHost& host)
{
    return std::make_unique<HostModule>(host, make_host_control(host.loop(), host.runner(), host.log()),
                                        [] { return host_name(); });
}

} // namespace wolng
