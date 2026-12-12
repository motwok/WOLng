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

#include "platform/platform.hpp"

#include <netinet/in.h>
#include <sys/socket.h>

#include <cstring>
#include <string>

namespace wolng {

struct SockAddr {
    sockaddr_storage storage{};
    socklen_t length = 0;

    const sockaddr* get() const { return reinterpret_cast<const sockaddr*>(&storage); }
    sockaddr* get_mut() { return reinterpret_cast<sockaddr*>(&storage); }
};

inline SockAddr to_sockaddr(const IpAddress& ip, std::uint16_t port)
{
    SockAddr a;
    if (ip.family == Family::v4) {
        auto* in = reinterpret_cast<sockaddr_in*>(&a.storage);
        in->sin_family = AF_INET;
        in->sin_port = htons(port);
        std::memcpy(&in->sin_addr, ip.bytes.data(), 4);
        a.length = sizeof(sockaddr_in);
    } else {
        auto* in6 = reinterpret_cast<sockaddr_in6*>(&a.storage);
        in6->sin6_family = AF_INET6;
        in6->sin6_port = htons(port);
        std::memcpy(&in6->sin6_addr, ip.bytes.data(), 16);
        a.length = sizeof(sockaddr_in6);
    }
    return a;
}

inline SockAddr wildcard_address(Family family, std::uint16_t port)
{
    IpAddress ip;
    ip.family = family;
    return to_sockaddr(ip, port);
}

// false for families other than IPv4/IPv6
inline bool from_sockaddr(const sockaddr* sa, IpAddress& ip, std::uint16_t& port)
{
    if (sa->sa_family == AF_INET) {
        const auto* in = reinterpret_cast<const sockaddr_in*>(sa);
        ip = IpAddress{};
        ip.family = Family::v4;
        std::memcpy(ip.bytes.data(), &in->sin_addr, 4);
        port = ntohs(in->sin_port);
        return true;
    }
    if (sa->sa_family == AF_INET6) {
        const auto* in6 = reinterpret_cast<const sockaddr_in6*>(sa);
        ip = IpAddress{};
        ip.family = Family::v6;
        std::memcpy(ip.bytes.data(), &in6->sin6_addr, 16);
        port = ntohs(in6->sin6_port);
        return true;
    }
    return false;
}

// Destination address and iface from IP_PKTINFO / IPV6_PKTINFO (OS-specific).
void read_packet_info(const cmsghdr& c, Datagram& d);

// SO_BINDTODEVICE (Linux) / IP_BOUND_IF (macOS); returns 0 or -1 with errno.
int bind_to_interface(int fd, Family family, const std::string& iface);

} // namespace wolng
