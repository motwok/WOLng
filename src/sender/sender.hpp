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
#include "core/message.hpp"
#include "core/net.hpp"
#include "core/otp.hpp"
#include "platform/platform.hpp"

#include <functional>
#include <ostream>
#include <span>
#include <string>
#include <vector>

namespace wolng {

// Everything the sender W5 needs from the outside (spec 17).
struct SenderEnv {
    std::string default_config;
    std::function<Expected<std::string>(const std::string& path)> read_file;
    std::function<Status(const std::string& path, const std::string& content)> write_file;
    const Clock* clock = nullptr;
    const HmacSha1* hmac = nullptr;
    std::function<void(std::span<std::uint8_t>)> random;
    std::function<Expected<IpAddress>(const std::string& host)> resolve;
    std::function<Status(const IpAddress& ip, std::uint16_t port, std::span<const std::uint8_t> payload)> send;
    std::function<void(std::int64_t unix_time)> sleep_until;
    std::function<std::string()> read_stdin;
    std::function<std::string()> host_name;
    const Translator* translator = nullptr;
    std::ostream* out = nullptr;
    std::ostream* err = nullptr;
};

int sender_cli(const std::vector<std::string>& args, SenderEnv& env);

// SD-8: true if the code of `action` at `step` equals a code of another action in step-1 .. step+1.
bool code_collides(const HmacSha1& hmac, std::span<const std::uint8_t> key, std::uint64_t step, Action action);

// main() of wolng.
int sender_main(int argc, char** argv);

} // namespace wolng
