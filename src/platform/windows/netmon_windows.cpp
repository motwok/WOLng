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

#include "platform/platform.hpp"
#include "platform/windows/api.hpp"

#include <cstring>
#include <mutex>
#include <vector>

namespace wolng {

namespace {

class WinNetworkMonitor final : public NetworkMonitor {
public:
    ~WinNetworkMonitor() override { stop(); }

    Expected<std::vector<NetInterface>> interfaces() override
    {
        ULONG size = 16 * 1024;
        std::vector<std::uint8_t> buffer;
        ULONG rc = ERROR_BUFFER_OVERFLOW;
        for (int attempt = 0; attempt < 3 && rc == ERROR_BUFFER_OVERFLOW; ++attempt) {
            buffer.resize(size);
            rc = win_api().GetAdaptersAddresses(
                AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr,
                reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
        }
        if (rc != NO_ERROR) {
            return make_error("err_system", {"GetAdaptersAddresses", win_error_text(rc)});
        }
        std::vector<NetInterface> out;
        for (auto* a = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()); a != nullptr; a = a->Next) {
            NetInterface nic;
            nic.index = a->IfIndex != 0 ? a->IfIndex : a->Ipv6IfIndex;
            nic.name = to_utf8(a->FriendlyName);
            nic.alias = a->AdapterName;
            nic.loopback = a->IfType == IF_TYPE_SOFTWARE_LOOPBACK;
            if (a->PhysicalAddressLength == 6) {
                Mac mac{};
                std::memcpy(mac.data(), a->PhysicalAddress, 6);
                nic.mac = mac;
            }
            for (auto* u = a->FirstUnicastAddress; u != nullptr; u = u->Next) {
                const auto* sa = u->Address.lpSockaddr;
                InterfaceAddress ia;
                if (sa->sa_family == AF_INET) {
                    std::memcpy(ia.address.bytes.data(), &reinterpret_cast<const sockaddr_in*>(sa)->sin_addr, 4);
                } else {
                    ia.address.family = Family::v6;
                    std::memcpy(ia.address.bytes.data(), &reinterpret_cast<const sockaddr_in6*>(sa)->sin6_addr, 16);
                }
                ia.prefix = u->OnLinkPrefixLength;
                nic.addresses.push_back(ia);
            }
            out.push_back(std::move(nic));
        }
        return out;
    }

    Status start(EventLoop& loop, std::function<void()> on_change) override
    {
        loop_ = &loop;
        on_change_ = std::move(on_change);
        auto& api = win_api();
        DWORD rc = api.NotifyIpInterfaceChange(AF_UNSPEC, &WinNetworkMonitor::on_interface, this, FALSE, &interface_);
        if (rc == NO_ERROR) {
            rc = api.NotifyUnicastIpAddressChange(AF_UNSPEC, &WinNetworkMonitor::on_address, this, FALSE, &address_);
        }
        if (rc != NO_ERROR) {
            stop();
            return make_error("err_system", {"NotifyIpInterfaceChange", win_error_text(rc)});
        }
        return ok_status();
    }

    void stop() override
    {
        if (interface_ != nullptr) {
            CancelMibChangeNotify2(interface_);
            interface_ = nullptr;
        }
        if (address_ != nullptr) {
            CancelMibChangeNotify2(address_);
            address_ = nullptr;
        }
    }

private:
    void notify()
    {
        loop_->post([this] { on_change_(); });
    }

    static void WINAPI on_interface(PVOID context, PMIB_IPINTERFACE_ROW, MIB_NOTIFICATION_TYPE)
    {
        static_cast<WinNetworkMonitor*>(context)->notify();
    }

    static void WINAPI on_address(PVOID context, PMIB_UNICASTIPADDRESS_ROW, MIB_NOTIFICATION_TYPE)
    {
        static_cast<WinNetworkMonitor*>(context)->notify();
    }

    EventLoop* loop_ = nullptr;
    std::function<void()> on_change_;
    HANDLE interface_ = nullptr;
    HANDLE address_ = nullptr;
};

} // namespace

std::unique_ptr<NetworkMonitor> make_network_monitor()
{
    return std::make_unique<WinNetworkMonitor>();
}

} // namespace wolng
