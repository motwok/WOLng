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

#include "sdk/module.hpp"

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace wolng {

// The module multiplex (spec 13f): a packet to the MAC of a group, checked against the group, goes on to all
// its targets (MOD-7). Groups may contain groups.
class Multiplex final : public Module {
public:
    explicit Multiplex(ModuleHost& host) : host_(host) {}

    const std::string& name() const override { return name_; }
    void configure(const ServiceConfig& config) override { groups_ = config.multiplex; }
    std::optional<Claim> claims(const Mac& mac) override;
    void ask(const Mac& mac, std::function<void(std::optional<Claim>)> done) override { done(claims(mac)); }
    bool supports(const Target&, Action, bool) const override { return true; }
    void perform(const Target&, const Mac&, const Request&, std::function<void(Outcome)> done) override;
    void handle(const Datagram& d, const PacketParse& parse, Event event) override;
    void list(std::function<void(Expected<std::vector<Target>>)> done) override;
    void state(const Target&, std::function<void(Expected<std::string>)> done) override
    {
        done(std::string("-"));
    }

private:
    static Target target_of(const MultiplexGroup& group);
    void run(const MultiplexGroup& group, const Datagram& d, const Packet& packet, Event event,
             std::set<std::string>& done);

    std::string name_ = "multiplex";
    ModuleHost& host_;
    std::vector<MultiplexGroup> groups_;
};

std::unique_ptr<Module> make_multiplex_module(ModuleHost& host);

} // namespace wolng
