// SPDX-License-Identifier: AGPL-3.0-or-later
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

int bind_to_interface(int fd, Family family, const std::string& iface)
{
    const unsigned index = posix_api().if_nametoindex(iface.c_str());
    if (index == 0) {
        return -1;
    }
    return family == Family::v4 ? posix_api().setsockopt(fd, IPPROTO_IP, IP_BOUND_IF, &index, sizeof index)
                                : posix_api().setsockopt(fd, IPPROTO_IPV6, IPV6_BOUND_IF, &index, sizeof index);
}

} // namespace wolng
