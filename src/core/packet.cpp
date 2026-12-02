// SPDX-License-Identifier: AGPL-3.0-or-later
#include "core/packet.hpp"

#include <algorithm>

namespace wolng {

PacketParse parse_packet(std::span<const std::uint8_t> payload)
{
    if (payload.size() != packet_size_plain && payload.size() != packet_size_password) {
        return {std::nullopt, "bad_length"};
    }
    for (std::size_t i = 0; i < 6; ++i) {
        if (payload[i] != 0xFF) {
            return {std::nullopt, "bad_sync"};
        }
    }
    Packet packet;
    std::copy_n(payload.begin() + 6, 6, packet.mac.begin());
    for (std::size_t rep = 1; rep < 16; ++rep) {
        if (!std::equal(packet.mac.begin(), packet.mac.end(), payload.begin() + 6 + 6 * rep)) {
            return {std::nullopt, "bad_mac_repeat"};
        }
    }
    if (!is_usable_mac(packet.mac)) {
        return {std::nullopt, "bad_mac"};
    }
    if (payload.size() == packet_size_password) {
        const auto* p = payload.data() + packet_size_plain;
        Password pw;
        pw.keyid = (std::uint32_t{p[0]} << 16) | (std::uint32_t{p[1]} << 8) | p[2];
        pw.code = (std::uint32_t{p[3]} << 16) | (std::uint32_t{p[4]} << 8) | p[5];
        if (pw.keyid == 0) {
            return {std::nullopt, "bad_keyid"};
        }
        if (pw.code >= code_modulus) {
            return {std::nullopt, "bad_code"};
        }
        packet.password = pw;
    }
    return {packet, {}};
}

std::vector<std::uint8_t> build_packet(const Packet& packet)
{
    std::vector<std::uint8_t> out(6, 0xFF);
    for (int rep = 0; rep < 16; ++rep) {
        out.insert(out.end(), packet.mac.begin(), packet.mac.end());
    }
    if (packet.password) {
        const auto k = packet.password->keyid;
        const auto c = packet.password->code;
        out.push_back(static_cast<std::uint8_t>(k >> 16));
        out.push_back(static_cast<std::uint8_t>(k >> 8));
        out.push_back(static_cast<std::uint8_t>(k));
        out.push_back(static_cast<std::uint8_t>(c >> 16));
        out.push_back(static_cast<std::uint8_t>(c >> 8));
        out.push_back(static_cast<std::uint8_t>(c));
    }
    return out;
}

} // namespace wolng
