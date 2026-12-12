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

#include "core/profile.hpp"

#include "core/text.hpp"

#include <algorithm>

namespace wolng {

const std::string& Profile::command(Action action) const
{
    switch (action) {
    case Action::start:
        return start;
    case Action::shutdown:
        return shutdown;
    case Action::stop:
        return stop;
    case Action::reset:
        return reset;
    case Action::restart:
        return restart;
    case Action::shutdown_now:
        return shutdown_now;
    default: { // update: profiles have no command for it (UPD-1)
        static const std::string none;
        return none;
    }
    }
}

bool valid_profile_name(std::string_view name)
{
    static constexpr std::string_view reserved[] = {
        "host",      "relay",     "hyperv",           "libvirt",        "docker",
        "compose",   "portainer", "docker-container", "docker-compose", "docker-portainer",
        "multiplex", "command"};
    if (name.empty() || std::any_of(std::begin(reserved), std::end(reserved),
                                    [name](std::string_view r) { return iequals(name, r); })) {
        return false;
    }
    return std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
               c == '.';
    });
}

Expected<std::vector<std::string>> parse_command(std::string_view text)
{
    std::vector<std::string> out;
    std::string current;
    bool in_arg = false;
    bool quoted = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (quoted) {
            if (c == '\\' && i + 1 < text.size() && (text[i + 1] == '"' || text[i + 1] == '\\')) {
                current.push_back(text[++i]);
            } else if (c == '"') {
                quoted = false;
            } else {
                current.push_back(c);
            }
            continue;
        }
        if (c == ' ' || c == '\t') {
            if (in_arg) {
                out.push_back(std::move(current));
                current.clear();
                in_arg = false;
            }
            continue;
        }
        in_arg = true;
        if (c == '"') {
            quoted = true;
        } else {
            current.push_back(c);
        }
    }
    if (quoted || (out.empty() && !in_arg)) {
        return make_error("err_cmd_syntax", {std::string(text)});
    }
    if (in_arg) {
        out.push_back(std::move(current));
    }
    return out;
}

std::vector<std::string> expand_command(const std::vector<std::string>& args, const CommandValues& values)
{
    std::vector<std::string> out;
    for (const auto& a : args) {
        if (a == "{mac}") {
            out.push_back(values.mac);
        } else if (a == "{id}") {
            out.push_back(values.id);
        } else if (a == "{name}") {
            out.push_back(values.name);
        } else {
            out.push_back(a);
        }
    }
    return out;
}

MachineList parse_machine_list(std::string_view text)
{
    MachineList out;
    for (const auto& raw : split(text, '\n')) {
        if (trim(raw).empty()) {
            continue;
        }
        // Tabs separate fields, so only spaces and CR are trimmed.
        const auto fields = split(raw.substr(0, raw.find_last_not_of(" \r") + 1), '\t');
        const auto mac = fields.size() == 3 ? parse_mac(trim(fields[0])) : std::nullopt;
        const auto id = fields.size() == 3 ? std::string(trim(fields[1])) : std::string();
        if (!mac || !is_usable_mac(*mac) || id.empty()) {
            out.bad_lines.emplace_back(trim(raw));
            continue;
        }
        auto it = std::find_if(out.machines.begin(), out.machines.end(), [&](const Machine& m) { return m.id == id; });
        if (it == out.machines.end()) {
            const auto name = std::string(trim(fields[2]));
            out.machines.push_back(Machine{id, name.empty() ? id : name, {}});
            it = out.machines.end() - 1;
        }
        if (std::find(it->macs.begin(), it->macs.end(), *mac) == it->macs.end()) {
            it->macs.push_back(*mac);
        }
    }
    return out;
}

std::string first_line(std::string_view text)
{
    const auto end = text.find('\n');
    return std::string(trim(text.substr(0, end)));
}

} // namespace wolng
