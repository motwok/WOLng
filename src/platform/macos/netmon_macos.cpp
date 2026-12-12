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

#include <net/if_dl.h>
#include <net/route.h>

#include <cerrno>
#include <map>

namespace wolng {

namespace {

std::uint8_t prefix_of(const sockaddr* mask)
{
    IpAddress ip;
    std::uint16_t port = 0;
    std::uint8_t bits = 0;
    if (mask != nullptr && from_sockaddr(mask, ip, port)) {
        for (auto b : ip.bytes) {
            for (; b & 0x80; b = static_cast<std::uint8_t>(b << 1)) {
                ++bits;
            }
        }
    }
    return bits;
}

class RouteSocketMonitor final : public NetworkMonitor {
public:
    ~RouteSocketMonitor() override { stop(); }

    Expected<std::vector<NetInterface>> interfaces() override
    {
        auto& api = posix_api();
        ifaddrs* list = nullptr;
        if (api.getifaddrs(&list) != 0) {
            return make_error("err_system", {"getifaddrs", errno_text(errno)});
        }
        std::map<std::string, NetInterface> by_name;
        for (const ifaddrs* a = list; a != nullptr; a = a->ifa_next) {
            auto& nic = by_name[a->ifa_name];
            nic.name = a->ifa_name;
            nic.index = api.if_nametoindex(a->ifa_name);
            nic.loopback = (a->ifa_flags & IFF_LOOPBACK) != 0;
            if (a->ifa_addr == nullptr) {
                continue;
            }
            if (a->ifa_addr->sa_family == AF_LINK) {
                const auto* dl = reinterpret_cast<const sockaddr_dl*>(a->ifa_addr);
                if (dl->sdl_alen == 6) {
                    Mac mac{};
                    std::memcpy(mac.data(), LLADDR(dl), 6);
                    nic.mac = mac;
                }
                continue;
            }
            InterfaceAddress ia;
            std::uint16_t port = 0;
            if (from_sockaddr(a->ifa_addr, ia.address, port)) {
                ia.prefix = prefix_of(a->ifa_netmask);
                nic.addresses.push_back(ia);
            }
        }
        api.freeifaddrs(list);
        std::vector<NetInterface> out;
        for (auto& [name, nic] : by_name) {
            out.push_back(std::move(nic));
        }
        return out;
    }

    Status start(EventLoop& loop, std::function<void()> on_change) override
    {
        const int fd = posix_api().socket(PF_ROUTE, SOCK_RAW, AF_UNSPEC);
        if (fd < 0) {
            return make_error("err_system", {"route socket", errno_text(errno)});
        }
        posix_api().fcntl(fd, F_SETFL, O_NONBLOCK);
        posix_api().fcntl(fd, F_SETFD, FD_CLOEXEC);
        loop_ = &static_cast<PosixLoop&>(loop);
        fd_ = fd;
        return loop_->watch_fd(fd, [fd, on_change = std::move(on_change)] {
            char buffer[8192];
            while (posix_api().read(fd, buffer, sizeof buffer) > 0) {
            }
            on_change();
        });
    }

    void stop() override
    {
        if (fd_ >= 0) {
            loop_->unwatch_fd(fd_);
            posix_api().close(fd_);
            fd_ = -1;
        }
    }

private:
    PosixLoop* loop_ = nullptr;
    int fd_ = -1;
};

} // namespace

std::unique_ptr<NetworkMonitor> make_network_monitor()
{
    return std::make_unique<RouteSocketMonitor>();
}

} // namespace wolng
