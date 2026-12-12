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

#include "platform/console.hpp"
#include "platform/crypto.hpp"
#include "sender/sender.hpp"

#include <chrono>
#include <iostream>
#include <iterator>
#include <thread>

namespace wolng {

int sender_main(int argc, char** argv)
{
    init_console();
    auto translator = make_translator();
    std::unique_ptr<UdpSender> udp;
    SenderEnv env;
    env.default_config = default_sender_config();
    env.read_file = read_private_file;
    env.write_file = write_private_file;
    env.clock = &system_clock();
    env.hmac = &system_hmac();
    env.random = [](std::span<std::uint8_t> out) { system_random(out); };
    env.resolve = resolve_host;
    env.send = [&udp](const IpAddress& ip, std::uint16_t port, std::span<const std::uint8_t> payload) {
        udp = make_udp_sender();
        return udp->send(ip, port, payload, {});
    };
    env.sleep_until = sleep_until_unix;
    env.read_stdin = read_all_stdin;
    env.host_name = host_name;
    env.translator = translator.get();
    env.out = &std::cout;
    env.err = &std::cerr;
    return sender_cli(command_line_args(argc, argv), env);
}

} // namespace wolng
