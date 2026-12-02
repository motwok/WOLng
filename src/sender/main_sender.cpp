// SPDX-License-Identifier: AGPL-3.0-or-later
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
    env.sleep_until = [](std::int64_t unix_time) {
        std::this_thread::sleep_until(std::chrono::system_clock::time_point(std::chrono::seconds(unix_time)));
    };
    env.read_stdin = [] {
        return std::string(std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>());
    };
    env.host_name = host_name;
    env.translator = translator.get();
    env.out = &std::cout;
    env.err = &std::cerr;
    return sender_cli(command_line_args(argc, argv), env);
}

} // namespace wolng
