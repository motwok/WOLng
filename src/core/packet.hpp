// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "core/mac.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace wolng {

inline constexpr std::size_t packet_size_plain = 102;
inline constexpr std::size_t packet_size_password = 108;
inline constexpr std::uint32_t max_keyid = 0xFFFFFF;
inline constexpr std::uint32_t code_modulus = 1000000;

struct Password {
    std::uint32_t keyid = 0;
    std::uint32_t code = 0;

    bool operator==(const Password&) const = default;
};

struct Packet {
    Mac mac{};
    std::optional<Password> password;

    bool operator==(const Packet&) const = default;
};

// packet is set once PKT-1/PKT-2 hold; reason is set for any violation. With a bad password (PKT-3)
// both are set and packet has no password: such a packet is still forwarded unchecked (RL-6).
struct PacketParse {
    std::optional<Packet> packet;
    std::string_view reason;

    bool valid() const { return packet.has_value() && reason.empty(); }
};

PacketParse parse_packet(std::span<const std::uint8_t> payload);

std::vector<std::uint8_t> build_packet(const Packet& packet);

} // namespace wolng
