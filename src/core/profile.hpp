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
#include "core/mac.hpp"
#include "core/otp.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace wolng {

// Profile of the command module (BM-1); empty commands are not supported actions.
struct Profile {
    std::string name;
    std::string list;
    std::string status;
    std::string start;
    std::string shutdown;
    std::string shutdown_now;
    std::string stop;
    std::string reset;
    std::string restart;
    std::vector<std::string> running_states{"running"};
    std::uint32_t timeout = 60;
    std::string run_as;

    // Command of an action (OTP-2); empty if none.
    const std::string& command(Action action) const;
    bool operator==(const Profile&) const = default;
};

// Profile names: letters, digits, '-', '_', '.'; not a native platform (CFG-8).
bool valid_profile_name(std::string_view name);

// BM-2: split at spaces, "..." groups, \" and \\ are escapes inside quotes.
Expected<std::vector<std::string>> parse_command(std::string_view text);

struct CommandValues {
    std::string mac;
    std::string id;
    std::string name;
};

// Replaces arguments that are exactly {mac}, {id} or {name} (BM-2).
std::vector<std::string> expand_command(const std::vector<std::string>& args, const CommandValues& values);

// A VM, container or stack of a platform (spec 2).
struct Machine {
    std::string id;
    std::string name;
    std::vector<Mac> macs;

    bool operator==(const Machine&) const = default;
};

struct MachineList {
    std::vector<Machine> machines;
    std::vector<std::string> bad_lines;
};

// BM-3: "MAC<TAB>ID<TAB>Name" per line; machines in order of their first line.
MachineList parse_machine_list(std::string_view text);

// First line of the status output, trimmed (BM-4).
std::string first_line(std::string_view text);

} // namespace wolng
