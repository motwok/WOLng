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

#include "platform/posix/api.hpp"
#include "platform/posix/sockaddr.hpp"

#include <netinet/in.h>

namespace wolng {

void read_packet_info(const cmsghdr& c, Datagram& d)
{
    if (c.cmsg_level == IPPROTO_IP && c.cmsg_type == IP_PKTINFO) {
        in_pktinfo info{};
        std::memcpy(&info, CMSG_DATA(&c), sizeof info);
        d.destination = IpAddress{};
        d.destination.family = Family::v4;
        std::memcpy(d.destination.bytes.data(), &info.ipi_addr, 4);
        d.interface_index = static_cast<std::uint32_t>(info.ipi_ifindex);
    } else if (c.cmsg_level == IPPROTO_IPV6 && c.cmsg_type == IPV6_PKTINFO) {
        in6_pktinfo info{};
        std::memcpy(&info, CMSG_DATA(&c), sizeof info);
        d.destination = IpAddress{};
        d.destination.family = Family::v6;
        std::memcpy(d.destination.bytes.data(), &info.ipi6_addr, 16);
        d.interface_index = info.ipi6_ifindex;
    }
}

int bind_to_interface(int fd, Family, const std::string& iface)
{
    return posix_api().setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, iface.c_str(), static_cast<socklen_t>(iface.size()));
}

} // namespace wolng
