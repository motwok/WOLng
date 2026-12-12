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

#include "core/text.hpp"
#include "platform/windows/loop_windows.hpp"

#include <map>
#include <memory>
#include <utility>

namespace wolng {

namespace {

Error socket_error(const char* what, std::uint16_t port, Family family, int error)
{
    return make_error("err_socket", {what, std::to_string(port), family == Family::v4 ? "IPv4" : "IPv6",
                                     win_error_text(static_cast<DWORD>(error))});
}

struct SockAddr {
    sockaddr_storage storage{};
    int length = 0;
};

SockAddr to_sockaddr(const IpAddress& ip, std::uint16_t port)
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

bool from_sockaddr(const sockaddr* sa, IpAddress& ip, std::uint16_t& port)
{
    ip = IpAddress{};
    if (sa->sa_family == AF_INET) {
        const auto* in = reinterpret_cast<const sockaddr_in*>(sa);
        std::memcpy(ip.bytes.data(), &in->sin_addr, 4);
        port = ntohs(in->sin_port);
        return true;
    }
    if (sa->sa_family == AF_INET6) {
        const auto* in6 = reinterpret_cast<const sockaddr_in6*>(sa);
        ip.family = Family::v6;
        std::memcpy(ip.bytes.data(), &in6->sin6_addr, 16);
        port = ntohs(in6->sin6_port);
        return true;
    }
    return false;
}

// One wildcard socket with a pending WSARecvMsg.
struct Receiver {
    SOCKET socket = INVALID_SOCKET;
    std::uint16_t port = 0;
    bool closed = false;
    LPFN_WSARECVMSG recvmsg = nullptr;
    IoOperation op;
    char buffer[2048];
    char control[256];
    sockaddr_storage from{};
    WSABUF data{};
    WSAMSG msg{};
};

class WinUdpListener final : public UdpListener {
public:
    WinUdpListener(WinLoop& loop, std::function<void(const Datagram&)> on_datagram)
        : loop_(loop), on_datagram_(std::move(on_datagram))
    {
        ensure_winsock();
    }

    ~WinUdpListener() override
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
        auto& api = win_api();
        const int af = family == Family::v4 ? AF_INET : AF_INET6;
        const SOCKET s =
            api.WSASocketW(af, SOCK_DGRAM, IPPROTO_UDP, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
        if (s == INVALID_SOCKET) {
            return socket_error("socket", port, family, WSAGetLastError());
        }
        const DWORD one = 1;
        const char* opt = reinterpret_cast<const char*>(&one);
        int rc = family == Family::v6 ? api.setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, opt, sizeof one) : 0;
        if (rc == 0) {
            rc = family == Family::v6 ? api.setsockopt(s, IPPROTO_IPV6, IPV6_PKTINFO, opt, sizeof one)
                                      : api.setsockopt(s, IPPROTO_IP, IP_PKTINFO, opt, sizeof one);
        }
        auto r = std::make_shared<Receiver>();
        r->socket = s;
        r->port = port;
        GUID guid = WSAID_WSARECVMSG;
        DWORD bytes = 0;
        BOOL no_reset = FALSE;
        if (rc == 0) {
            rc = api.WSAIoctl(s, SIO_GET_EXTENSION_FUNCTION_POINTER, &guid, sizeof guid, &r->recvmsg, sizeof r->recvmsg,
                              &bytes, nullptr, nullptr);
        }
        if (rc == 0) {
            rc = api.WSAIoctl(s, SIO_UDP_CONNRESET, &no_reset, sizeof no_reset, nullptr, 0, &bytes, nullptr, nullptr);
        }
        const auto addr = to_sockaddr(IpAddress{family, {}}, port);
        if (rc == 0) {
            rc = api.bind(s, reinterpret_cast<const sockaddr*>(&addr.storage), addr.length);
        }
        if (rc != 0) {
            const int error = WSAGetLastError();
            closesocket(s);
            return socket_error("bind", port, family, error);
        }
        auto st = loop_.associate(reinterpret_cast<HANDLE>(s));
        if (!st) {
            closesocket(s);
            return st;
        }
        r->op.done = [this, weak = std::weak_ptr<Receiver>(r)](DWORD bytes) {
            if (auto self = weak.lock()) {
                completed(self, bytes);
            }
        };
        sockets_[{port, family}] = r;
        start(r);
        return ok_status();
    }

    void close(std::uint16_t port, Family family) override
    {
        const auto it = sockets_.find({port, family});
        if (it == sockets_.end()) {
            return;
        }
        auto r = it->second;
        sockets_.erase(it);
        r->closed = true;
        closesocket(r->socket);
        // The aborted receive still completes; keep the buffers alive until then.
        r->op.done = [r](DWORD) mutable { r.reset(); };
    }

    bool is_open(std::uint16_t port, Family family) const override { return sockets_.count({port, family}) != 0; }

private:
    void completed(const std::shared_ptr<Receiver>& r, DWORD bytes)
    {
        DWORD transferred = 0;
        DWORD flags = 0;
        const bool ok = WSAGetOverlappedResult(r->socket, &r->op.overlapped, &transferred, FALSE, &flags);
        // Longer than the buffer: delivered one byte longer, so it is never a valid packet.
        const bool truncated = !ok && WSAGetLastError() == WSAEMSGSIZE;
        if (ok || truncated) {
            Datagram d;
            d.local_port = r->port;
            d.payload.assign(r->buffer, r->buffer + bytes);
            if (truncated) {
                d.payload.push_back(0);
            }
            from_sockaddr(reinterpret_cast<const sockaddr*>(&r->from), d.source, d.source_port);
            for (WSACMSGHDR* c = WSA_CMSG_FIRSTHDR(&r->msg); c != nullptr; c = WSA_CMSG_NXTHDR(&r->msg, c)) {
                if (c->cmsg_level == IPPROTO_IP && c->cmsg_type == IP_PKTINFO) {
                    const auto* info = reinterpret_cast<const IN_PKTINFO*>(WSA_CMSG_DATA(c));
                    d.destination = IpAddress{};
                    std::memcpy(d.destination.bytes.data(), &info->ipi_addr, 4);
                    d.interface_index = info->ipi_ifindex;
                } else if (c->cmsg_level == IPPROTO_IPV6 && c->cmsg_type == IPV6_PKTINFO) {
                    const auto* info = reinterpret_cast<const IN6_PKTINFO*>(WSA_CMSG_DATA(c));
                    d.destination = IpAddress{Family::v6, {}};
                    std::memcpy(d.destination.bytes.data(), &info->ipi6_addr, 16);
                    d.interface_index = info->ipi6_ifindex;
                }
            }
            on_datagram_(d);
        }
        if (!r->closed) {
            start(r);
        }
    }

    static void start(const std::shared_ptr<Receiver>& r)
    {
        r->op.overlapped = OVERLAPPED{};
        r->data.buf = r->buffer;
        r->data.len = sizeof r->buffer;
        r->msg = WSAMSG{};
        r->msg.name = reinterpret_cast<sockaddr*>(&r->from);
        r->msg.namelen = sizeof r->from;
        r->msg.lpBuffers = &r->data;
        r->msg.dwBufferCount = 1;
        r->msg.Control.buf = r->control;
        r->msg.Control.len = sizeof r->control;
        r->recvmsg(r->socket, &r->msg, nullptr, &r->op.overlapped, nullptr);
    }

    WinLoop& loop_;
    std::function<void(const Datagram&)> on_datagram_;
    std::map<std::pair<std::uint16_t, Family>, std::shared_ptr<Receiver>> sockets_;
};

class WinUdpSender final : public UdpSender {
public:
    WinUdpSender() { ensure_winsock(); }

    ~WinUdpSender() override
    {
        for (const auto& [key, s] : sockets_) {
            closesocket(s.socket);
        }
    }

    Status send(const IpAddress& destination, std::uint16_t port, std::span<const std::uint8_t> payload,
                const std::string& iface) override
    {
        auto s = socket_for(destination.family, iface);
        if (!s) {
            return s.error();
        }
        const auto addr = to_sockaddr(destination, port);
        if (win_api().sendto(*s, reinterpret_cast<const char*>(payload.data()), static_cast<int>(payload.size()), 0,
                             reinterpret_cast<const sockaddr*>(&addr.storage), addr.length) == SOCKET_ERROR) {
            return make_error("err_send", {format_ip(destination), std::to_string(port),
                                           win_error_text(static_cast<DWORD>(WSAGetLastError()))});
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
        SOCKET socket = INVALID_SOCKET;
        std::uint16_t port = 0;
    };

    static DWORD interface_index(const std::string& name)
    {
        if (const auto n = parse_uint(name, 0xFFFFFFFF)) {
            return static_cast<DWORD>(*n);
        }
        NET_LUID luid{};
        NET_IFINDEX index = 0;
        if (win_api().ConvertInterfaceAliasToLuid(to_wide(name).c_str(), &luid) != NO_ERROR ||
            win_api().ConvertInterfaceLuidToIndex(&luid, &index) != NO_ERROR) {
            return 0;
        }
        return index;
    }

    Expected<SOCKET> socket_for(Family family, const std::string& iface)
    {
        const auto key = std::make_pair(family, iface);
        const auto it = sockets_.find(key);
        if (it != sockets_.end()) {
            return it->second.socket;
        }
        auto& api = win_api();
        const SOCKET s = api.WSASocketW(family == Family::v4 ? AF_INET : AF_INET6, SOCK_DGRAM, IPPROTO_UDP, nullptr, 0,
                                        WSA_FLAG_NO_HANDLE_INHERIT);
        if (s == INVALID_SOCKET) {
            return socket_error("socket", 0, family, WSAGetLastError());
        }
        const DWORD one = 1;
        int rc = family == Family::v4
                     ? api.setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&one), sizeof one)
                     : 0;
        if (rc == 0 && !iface.empty()) {
            const DWORD index = interface_index(iface);
            if (index == 0) {
                closesocket(s);
                return make_error("err_send_socket", {iface, win_error_text(ERROR_NOT_FOUND)});
            }
            // IP_UNICAST_IF takes the index in network byte order for IPv4.
            const DWORD value = family == Family::v4 ? htonl(index) : index;
            rc = family == Family::v4
                     ? api.setsockopt(s, IPPROTO_IP, IP_UNICAST_IF, reinterpret_cast<const char*>(&value), sizeof value)
                     : api.setsockopt(s, IPPROTO_IPV6, IPV6_UNICAST_IF, reinterpret_cast<const char*>(&value),
                                      sizeof value);
        }
        auto addr = to_sockaddr(IpAddress{family, {}}, 0);
        if (rc == 0) {
            rc = api.bind(s, reinterpret_cast<const sockaddr*>(&addr.storage), addr.length);
        }
        int len = sizeof addr.storage;
        if (rc == 0) {
            rc = api.getsockname(s, reinterpret_cast<sockaddr*>(&addr.storage), &len);
        }
        if (rc != 0) {
            const int error = WSAGetLastError();
            closesocket(s);
            return make_error("err_send_socket",
                              {iface.empty() ? "-" : iface, win_error_text(static_cast<DWORD>(error))});
        }
        IpAddress ignored;
        std::uint16_t local_port = 0;
        from_sockaddr(reinterpret_cast<const sockaddr*>(&addr.storage), ignored, local_port);
        sockets_[key] = Socket{s, local_port};
        return s;
    }

    std::map<std::pair<Family, std::string>, Socket> sockets_;
};

} // namespace

std::unique_ptr<UdpListener> make_udp_listener(EventLoop& loop, std::function<void(const Datagram&)> on_datagram)
{
    return std::make_unique<WinUdpListener>(static_cast<WinLoop&>(loop), std::move(on_datagram));
}

std::unique_ptr<UdpSender> make_udp_sender()
{
    return std::make_unique<WinUdpSender>();
}

Expected<IpAddress> resolve_host(const std::string& host)
{
    ensure_winsock();
    ADDRINFOW hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    ADDRINFOW* list = nullptr;
    const int rc = win_api().GetAddrInfoW(to_wide(host).c_str(), nullptr, &hints, &list);
    if (rc != 0) {
        return make_error("err_resolve", {host, win_error_text(static_cast<DWORD>(rc))});
    }
    std::optional<IpAddress> v4;
    std::optional<IpAddress> v6;
    for (const ADDRINFOW* ai = list; ai != nullptr; ai = ai->ai_next) {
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
    win_api().FreeAddrInfoW(list);
    if (v4) {
        return *v4;
    }
    if (v6) {
        return *v6;
    }
    return make_error("err_resolve", {host, "no address"});
}

} // namespace wolng
