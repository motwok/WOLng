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

#include "modules/multiplex/multiplex.hpp"

namespace wolng {

namespace {

const MultiplexGroup* by_mac(const std::vector<MultiplexGroup>& groups, const Mac& mac)
{
    for (const auto& g : groups) {
        if (g.mac == mac) {
            return &g;
        }
    }
    return nullptr;
}

void discard(Logger& log, Event event, std::string_view reason)
{
    event.name = "discarded";
    event.level = discard_level(reason);
    event.add("reason", std::string(reason));
    log.write(event);
}

} // namespace

Target Multiplex::target_of(const MultiplexGroup& group)
{
    return Target{group.id(), group.name, {*group.mac}};
}

std::optional<Claim> Multiplex::claims(const Mac& mac)
{
    const auto* group = by_mac(groups_, mac);
    if (group == nullptr) {
        return std::nullopt;
    }
    return Claim{target_of(*group), true};
}

void Multiplex::perform(const Target&, const Mac&, const Request&, std::function<void(Outcome)> done)
{
    done(Outcome::failed(make_error("err_raw_module", {name_})));
}

void Multiplex::list(std::function<void(Expected<std::vector<Target>>)> done)
{
    std::vector<Target> targets;
    for (const auto& g : groups_) {
        targets.push_back(target_of(g));
    }
    done(std::move(targets));
}

void Multiplex::handle(const Datagram& d, const PacketParse& parse, Event event)
{
    const auto* group = by_mac(groups_, parse.packet->mac);
    if (group == nullptr) {
        discard(host_.log(), std::move(event), "unknown_target");
        return;
    }
    if (!parse.valid()) {
        event.add("target", group->id());
        discard(host_.log(), std::move(event), parse.reason);
        return;
    }
    std::set<std::string> done;
    run(*group, d, *parse.packet, std::move(event), done);
}

void Multiplex::run(const MultiplexGroup& group, const Datagram& d, const Packet& packet, Event event,
                    std::set<std::string>& done)
{
    done.insert(group.name);
    const auto id = group.id();
    const auto r = host_.check(d, packet, id, event);
    if (!r) {
        return;
    }
    event.name = "executed";
    event.level = Level::info;
    event.add("name", group.name).add("members", std::to_string(group.targets.size()));
    host_.log().write(event);
    std::vector<std::string> others;
    for (const auto& t : group.targets) {
        const auto* sub = find_group(groups_, t);
        if (sub == nullptr) {
            others.push_back(t);
            continue;
        }
        if (done.count(sub->name) != 0) {
            continue;
        }
        // A contained group is checked with its own MAC and grant (MUX-3).
        Packet inner = packet;
        inner.mac = *sub->mac;
        Event e{"discarded", Level::info, {}};
        if (const auto* src = event.find("src")) {
            e.add("src", *src);
        }
        e.add("via", id).add("mac", format_mac(inner.mac));
        run(*sub, d, inner, std::move(e), done);
    }
    if (!others.empty()) {
        host_.inject(others, Injection{d, packet, *r, id});
    }
}

std::unique_ptr<Module> make_multiplex_module(ModuleHost& host)
{
    return std::make_unique<Multiplex>(host);
}

} // namespace wolng
