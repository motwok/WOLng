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
#include "platform/posix/loop.hpp"
#include "platform/posix/sockaddr.hpp"

#include <netinet/in.h>

#include <cerrno>
#include <cstring>
#include <map>
#include <utility>

namespace wolng {

namespace {

#if defined(IP_RECVPKTINFO)
constexpr int ipv4_pktinfo_option = IP_RECVPKTINFO;
#else
constexpr int ipv4_pktinfo_option = IP_PKTINFO;
#endif

Error socket_error(const char* what, std::uint16_t port, Family family, int error)
{
    return make_error("err_socket",
                      {what, std::to_string(port), family == Family::v4 ? "IPv4" : "IPv6", errno_text(error)});
}

class PosixUdpListener final : public UdpListener {
public:
    PosixUdpListener(PosixLoop& loop, std::function<void(const Datagram&)> on_datagram)
        : loop_(loop), on_datagram_(std::move(on_datagram))
    {
    }

    ~PosixUdpListener() override
    {
        while (!sockets_.empty()) {
            close(sockets_.begin()->first.first, sockets_.begin()->first.second);
        }
    }

    Status open(std::uint16_t port, Family family) override
    {
        if (is_open(port, family)) {
            return ok_status();
        }
        auto& api = posix_api();
        const int domain = family == Family::v4 ? AF_INET : AF_INET6;
        const int fd = api.socket(domain, SOCK_DGRAM, 0);
        if (fd < 0) {
            return socket_error("socket", port, family, errno);
        }
        const int one = 1;
        api.fcntl(fd, F_SETFD, FD_CLOEXEC);
        api.fcntl(fd, F_SETFL, O_NONBLOCK);
        int rc = 0;
        if (family == Family::v6) {
            rc = api.setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &one, sizeof one);
            if (rc == 0) {
                rc = api.setsockopt(fd, IPPROTO_IPV6, IPV6_RECVPKTINFO, &one, sizeof one);
            }
        } else {
            rc = api.setsockopt(fd, IPPROTO_IP, ipv4_pktinfo_option, &one, sizeof one);
        }
        if (rc != 0) {
            const int error = errno;
            api.close(fd);
            return socket_error("setsockopt", port, family, error);
        }
        SockAddr addr = wildcard_address(family, port);
        if (api.bind(fd, addr.get(), addr.length) != 0) {
            const int error = errno;
            api.close(fd);
            return socket_error("bind", port, family, error);
        }
        auto st = loop_.watch_fd(fd, [this, fd, port] { receive(fd, port); });
        if (!st) {
            api.close(fd);
            return st;
        }
        sockets_[{port, family}] = fd;
        return ok_status();
    }

    void close(std::uint16_t port, Family family) override
    {
        const auto it = sockets_.find({port, family});
        if (it == sockets_.end()) {
            return;
        }
        loop_.unwatch_fd(it->second);
        posix_api().close(it->second);
        sockets_.erase(it);
    }

    bool is_open(std::uint16_t port, Family family) const override { return sockets_.count({port, family}) != 0; }

private:
    void receive(int fd, std::uint16_t port)
    {
        for (;;) {
            std::uint8_t buffer[2048];
            alignas(cmsghdr) char control[256];
            sockaddr_storage from{};
            iovec iov{buffer, sizeof buffer};
            msghdr msg{};
            msg.msg_name = &from;
            msg.msg_namelen = sizeof from;
            msg.msg_iov = &iov;
            msg.msg_iovlen = 1;
            msg.msg_control = control;
            msg.msg_controllen = sizeof control;
            const auto n = posix_api().recvmsg(fd, &msg, 0);
            if (n < 0) {
                return;
            }
            Datagram d;
            d.local_port = port;
            d.payload.assign(buffer, buffer + n);
            if ((msg.msg_flags & MSG_TRUNC) != 0) {
                d.payload.push_back(0); // longer than the buffer: never a valid packet
            }
            from_sockaddr(reinterpret_cast<const sockaddr*>(&from), d.source, d.source_port);
            for (cmsghdr* c = CMSG_FIRSTHDR(&msg); c != nullptr; c = CMSG_NXTHDR(&msg, c)) {
                read_packet_info(*c, d);
            }
            on_datagram_(d);
        }
    }

    PosixLoop& loop_;
    std::function<void(const Datagram&)> on_datagram_;
    std::map<std::pair<std::uint16_t, Family>, int> sockets_;
};

class PosixUdpSender final : public UdpSender {
public:
    ~PosixUdpSender() override
    {
        for (const auto& [key, s] : sockets_) {
            posix_api().close(s.fd);
        }
    }

    Status send(const IpAddress& destination, std::uint16_t port, std::span<const std::uint8_t> payload,
                const std::string& iface) override
    {
        auto fd = socket_for(destination.family, iface);
        if (!fd) {
            return fd.error();
        }
        SockAddr addr = to_sockaddr(destination, port);
        if (posix_api().sendto(*fd, payload.data(), payload.size(), 0, addr.get(), addr.length) < 0) {
            return make_error("err_send", {format_ip(destination), std::to_string(port), errno_text(errno)});
        }
        return ok_status();
    }

    bool is_own_port(std::uint16_t port) const override
    {
        for (const auto& [key, s] : sockets_) {
            if (s.port == port) {
                return true;
            }
        }
        return false;
    }

private:
    struct Socket {
        int fd = -1;
        std::uint16_t port = 0;
    };

    Expected<int> socket_for(Family family, const std::string& iface)
    {
        const auto key = std::make_pair(family, iface);
        const auto it = sockets_.find(key);
        if (it != sockets_.end()) {
            return it->second.fd;
        }
        auto& api = posix_api();
        const int fd = api.socket(family == Family::v4 ? AF_INET : AF_INET6, SOCK_DGRAM, 0);
        if (fd < 0) {
            return socket_error("socket", 0, family, errno);
        }
        api.fcntl(fd, F_SETFD, FD_CLOEXEC);
        const int one = 1;
        int rc = family == Family::v4 ? api.setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof one) : 0;
        if (rc == 0 && !iface.empty()) {
            rc = bind_to_interface(fd, family, iface);
        }
        SockAddr addr = wildcard_address(family, 0);
        if (rc == 0) {
            rc = api.bind(fd, addr.get(), addr.length);
        }
        socklen_t len = sizeof addr.storage;
        if (rc == 0) {
            rc = api.getsockname(fd, addr.get_mut(), &len);
        }
        if (rc != 0) {
            const int error = errno;
            api.close(fd);
            return make_error("err_send_socket", {iface.empty() ? "-" : iface, errno_text(error)});
        }
        IpAddress ignored;
        std::uint16_t local_port = 0;
        from_sockaddr(addr.get(), ignored, local_port);
        sockets_[key] = Socket{fd, local_port};
        return fd;
    }

    std::map<std::pair<Family, std::string>, Socket> sockets_;
};

} // namespace

std::unique_ptr<UdpListener> make_udp_listener(EventLoop& loop, std::function<void(const Datagram&)> on_datagram)
{
    return std::make_unique<PosixUdpListener>(static_cast<PosixLoop&>(loop), std::move(on_datagram));
}

std::unique_ptr<UdpSender> make_udp_sender()
{
    return std::make_unique<PosixUdpSender>();
}

Expected<IpAddress> resolve_host(const std::string& host)
{
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* list = nullptr;
    const int rc = posix_api().getaddrinfo(host.c_str(), nullptr, &hints, &list);
    if (rc != 0) {
        return make_error("err_resolve", {host, gai_strerror(rc)});
    }
    std::optional<IpAddress> v4;
    std::optional<IpAddress> v6;
    for (const addrinfo* ai = list; ai != nullptr; ai = ai->ai_next) {
        IpAddress ip;
        std::uint16_t port = 0;
        if (!from_sockaddr(ai->ai_addr, ip, port)) {
            continue;
        }
        auto& slot = ip.family == Family::v4 ? v4 : v6;
        if (!slot) {
            slot = ip;
        }
    }
    posix_api().freeaddrinfo(list);
    if (v4) {
        return *v4;
    }
    if (v6) {
        return *v6;
    }
    return make_error("err_resolve", {host, "no address"});
}

} // namespace wolng
