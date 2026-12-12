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

#if defined(_WIN32)

#include "core/base32.hpp"
#include "platform/console.hpp"
#include "platform/host_hooks.hpp"
#include "platform/windows/api.hpp"
#include "platform/windows/host_windows.hpp"
#include "platform/windows/loop_windows.hpp"
#include "platform/windows/module_loader.hpp"
#include "platform/windows/process_windows.hpp"
#include "platform/windows/registry_store.hpp"
#include "platform/windows/translator_windows.hpp"
#include "unit/fakes.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <thread>

using namespace wolng;
using namespace wolng::test;

namespace {

// Host shutdown must never reach the real system in tests: both calls are replaced for the whole
// test program before any test runs.
std::vector<std::wstring> shutdown_calls;
DWORD shutdown_result = ERROR_SUCCESS;
BOOL abort_result = TRUE;
DWORD abort_error = ERROR_SUCCESS;

DWORD WINAPI fake_initiate(LPWSTR, LPWSTR message, DWORD, DWORD flags, DWORD)
{
    shutdown_calls.push_back(std::wstring(message) + L"/" + std::to_wstring(flags));
    const DWORD r = shutdown_result;
    if (shutdown_result == ERROR_SHUTDOWN_IS_SCHEDULED) {
        shutdown_result = ERROR_SUCCESS;
    }
    return r;
}

BOOL WINAPI fake_abort(LPWSTR)
{
    shutdown_calls.push_back(L"abort");
    SetLastError(abort_error);
    return abort_result;
}

const bool shutdown_guard = [] {
    win_api().InitiateShutdownW = fake_initiate;
    win_api().AbortSystemShutdownW = fake_abort;
    return true;
}();

struct Win : ::testing::Test {
    WinApi saved = win_api();
    std::wstring key = L"Software\\WOLngUnitTest" + std::to_wstring(GetCurrentProcessId());
    std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("wolng-unit-" + std::to_string(GetCurrentProcessId()));

    void SetUp() override
    {
        ASSERT_TRUE(shutdown_guard);
        std::filesystem::create_directories(dir);
    }

    void TearDown() override
    {
        win_api() = saved;
        RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str());
        RegDeleteKeyW(HKEY_CURRENT_USER, key.c_str());
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }

    static void run(EventLoop& loop)
    {
        const auto guard = loop.add_timer(std::chrono::seconds(15), [&loop] { loop.stop(); });
        loop.run();
        loop.cancel_timer(guard);
    }

    RegistryStore store(std::vector<std::wstring> trusted = {})
    {
        if (trusted.empty()) {
            trusted = {administrators_sid(), system_sid(), current_user_sid()};
        }
        return RegistryStore(HKEY_CURRENT_USER, key, trusted);
    }

    void set_value(const std::wstring& path, const wchar_t* name, DWORD type, const void* data, DWORD size)
    {
        HKEY k = nullptr;
        RegCreateKeyExW(HKEY_CURRENT_USER, (key + path).c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &k, nullptr);
        RegSetValueExW(k, name, 0, type, static_cast<const BYTE*>(data), size);
        RegCloseKey(k);
    }
};

} // namespace

TEST_F(Win, ApiHelpers)
{
    EXPECT_EQ(to_wide(""), L"");
    EXPECT_EQ(to_utf8(std::wstring()), "");
    EXPECT_EQ(to_utf8(static_cast<const wchar_t*>(nullptr)), "");
    EXPECT_EQ(to_utf8(to_wide("a\xC3\xA4")), "a\xC3\xA4");
    EXPECT_FALSE(win_error_text(ERROR_ACCESS_DENIED).empty());
    EXPECT_EQ(win_error_text(0x2FFFFFFF), "error 805306367");
    ensure_winsock();
    sleep_until_unix(0);
    std::istringstream in("abc");
    auto* previous = std::cin.rdbuf(in.rdbuf());
    EXPECT_EQ(read_all_stdin(), "abc");
    std::cin.rdbuf(previous);
}

TEST_F(Win, LoopPostTimersAndErrors)
{
    auto loop = make_event_loop();
    std::vector<std::string> order;
    std::thread([&] { loop->post([&] { order.push_back("posted"); }); }).join();
    const auto canceled = loop->add_timer(std::chrono::milliseconds(5), [&] { order.push_back("canceled"); });
    loop->cancel_timer(canceled);
    loop->cancel_timer(9999);
    loop->add_timer(std::chrono::milliseconds(0), [&] { order.push_back("zero"); });
    loop->add_timer(std::chrono::milliseconds(300), [&] {
        order.push_back("timer");
        loop->stop();
    });
    loop->add_timer(std::chrono::seconds(30), [] {}); // still pending when the loop is destroyed
    run(*loop);
    EXPECT_EQ(order, (std::vector<std::string>{"posted", "zero", "timer"}));
    EXPECT_FALSE(static_cast<WinLoop&>(*loop).associate(INVALID_HANDLE_VALUE));

    auto& api = win_api();
    api.GetQueuedCompletionStatusEx = [](HANDLE, LPOVERLAPPED_ENTRY, ULONG, PULONG, DWORD, BOOL) -> BOOL {
        return FALSE;
    };
    loop->run();
    api = saved;
    api.CreateThreadpoolTimer = [](PTP_TIMER_CALLBACK, PVOID, PTP_CALLBACK_ENVIRON) -> PTP_TIMER { return nullptr; };
    EXPECT_THROW(loop->add_timer(std::chrono::milliseconds(1), [] {}), std::runtime_error);
    api = saved;
    api.CreateIoCompletionPort = [](HANDLE, HANDLE, ULONG_PTR, DWORD) -> HANDLE { return nullptr; };
    EXPECT_THROW(make_event_loop(), std::runtime_error);
}

TEST_F(Win, LoopKeepsEventsAfterStop)
{
    auto loop = make_event_loop();
    int fired = 0;
    for (int i = 0; i < 2; ++i) {
        loop->add_timer(std::chrono::milliseconds(1), [&] {
            ++fired;
            loop->stop();
        });
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    loop->run();
    EXPECT_EQ(fired, 1);
    loop->run(); // the second timer came with the first one
    EXPECT_EQ(fired, 2);
}

TEST_F(Win, UdpRoundTrip)
{
    auto loop = make_event_loop();
    std::vector<Datagram> got;
    auto listener = make_udp_listener(*loop, [&](const Datagram& d) {
        got.push_back(d);
        if (got.size() == 3) {
            loop->stop();
        }
    });
    const std::uint16_t port = 47211;
    ASSERT_TRUE(listener->open(port, Family::v4));
    ASSERT_TRUE(listener->open(port, Family::v4));
    ASSERT_TRUE(listener->open(port, Family::v6));
    auto sender = make_udp_sender();
    const std::vector<std::uint8_t> data(102, 0xFF);
    ASSERT_TRUE(sender->send(ipv4(127, 0, 0, 1), port, data, {}));
    ASSERT_TRUE(sender->send(*parse_ip("::1"), port, data, {}));
    ASSERT_TRUE(sender->send(ipv4(127, 0, 0, 1), port, std::vector<std::uint8_t>(3000, 1), {}));
    run(*loop);
    ASSERT_EQ(got.size(), 3U);
    std::sort(got.begin(), got.end(), [](const Datagram& a, const Datagram& b) {
        return std::make_pair(a.destination.family, a.payload.size()) <
               std::make_pair(b.destination.family, b.payload.size());
    });
    EXPECT_EQ(got[0].payload, data);
    EXPECT_EQ(got[0].destination, ipv4(127, 0, 0, 1));
    EXPECT_NE(got[0].interface_index, 0U);
    EXPECT_TRUE(sender->is_own_port(got[0].source_port));
    EXPECT_FALSE(sender->is_own_port(1));
    EXPECT_EQ(got[1].payload.size(), 2049U);
    EXPECT_EQ(got[2].destination.family, Family::v6);

    auto other = make_udp_listener(*loop, [](const Datagram&) {});
    EXPECT_EQ(other->open(port, Family::v4).error().id, "err_socket");
    listener->close(port, Family::v4);
    listener->close(port, Family::v4);
    loop->add_timer(std::chrono::milliseconds(100), [&] { loop->stop(); });
    run(*loop); // completes the aborted receive
    EXPECT_FALSE(listener->is_open(port, Family::v4));
}

TEST_F(Win, UdpErrors)
{
    auto loop = make_event_loop();
    auto listener = make_udp_listener(*loop, [](const Datagram&) {});
    auto sender = make_udp_sender();
    const std::vector<std::uint8_t> one(1);
    auto& api = win_api();
    api.WSASocketW = [](int, int, int, LPWSAPROTOCOL_INFOW, GROUP, DWORD) -> SOCKET { return INVALID_SOCKET; };
    EXPECT_FALSE(listener->open(47212, Family::v4));
    EXPECT_FALSE(sender->send(ipv4(127, 0, 0, 1), 9, one, {}));
    api = saved;
    api.setsockopt = [](SOCKET, int, int, const char*, int) -> int { return SOCKET_ERROR; };
    EXPECT_FALSE(listener->open(47212, Family::v6));
    EXPECT_FALSE(sender->send(ipv4(127, 0, 0, 1), 9, one, {}));
    api = saved;
    api.WSAIoctl = [](SOCKET, DWORD, LPVOID, DWORD, LPVOID, DWORD, LPDWORD, LPWSAOVERLAPPED,
                      LPWSAOVERLAPPED_COMPLETION_ROUTINE) -> int { return SOCKET_ERROR; };
    EXPECT_FALSE(listener->open(47212, Family::v4));
    api = saved;
    api.CreateIoCompletionPort = [](HANDLE, HANDLE, ULONG_PTR, DWORD) -> HANDLE { return nullptr; };
    EXPECT_FALSE(listener->open(47212, Family::v4));
    api = saved;
    api.getsockname = [](SOCKET, sockaddr*, int*) -> int { return SOCKET_ERROR; };
    EXPECT_FALSE(sender->send(ipv4(127, 0, 0, 1), 9, one, {}));
    api = saved;
    api.sendto = [](SOCKET, const char*, int, int, const sockaddr*, int) -> int { return SOCKET_ERROR; };
    EXPECT_FALSE(sender->send(ipv4(127, 0, 0, 1), 9, one, {}));
    api = saved;
    // Bound to an interface by index or alias (IP_UNICAST_IF).
    EXPECT_TRUE(sender->send(ipv4(127, 0, 0, 1), 9, one, "1"));
    EXPECT_TRUE(sender->send(*parse_ip("::1"), 9, one, "Loopback Pseudo-Interface 1"));
    EXPECT_FALSE(sender->send(ipv4(127, 0, 0, 1), 9, one, "no such interface"));
}

TEST_F(Win, Resolve)
{
    EXPECT_EQ(*resolve_host("localhost"), ipv4(127, 0, 0, 1));
    static sockaddr_in6 v6{};
    static sockaddr unknown{};
    static ADDRINFOW second{};
    static ADDRINFOW first{};
    v6.sin6_family = AF_INET6;
    v6.sin6_addr.s6_addr[15] = 1;
    unknown.sa_family = AF_UNIX;
    second.ai_addr = reinterpret_cast<sockaddr*>(&v6);
    first.ai_addr = &unknown;
    first.ai_next = &second;
    auto& api = win_api();
    api.GetAddrInfoW = [](PCWSTR, PCWSTR, const ADDRINFOW*, PADDRINFOW* out) -> INT {
        *out = &first;
        return 0;
    };
    api.FreeAddrInfoW = [](PADDRINFOW) {};
    EXPECT_EQ(*resolve_host("x"), *parse_ip("::1"));
    first.ai_next = nullptr;
    EXPECT_FALSE(resolve_host("x"));
    api.GetAddrInfoW = [](PCWSTR, PCWSTR, const ADDRINFOW*, PADDRINFOW*) -> INT { return WSAHOST_NOT_FOUND; };
    EXPECT_FALSE(resolve_host("x"));
}

TEST_F(Win, NetworkMonitor)
{
    auto monitor = make_network_monitor();
    const auto list = monitor->interfaces();
    ASSERT_TRUE(list);
    const auto lo = std::find_if(list->begin(), list->end(), [](const NetInterface& n) { return n.loopback; });
    ASSERT_NE(lo, list->end());
    EXPECT_FALSE(lo->addresses.empty());

    static int calls = 0;
    calls = 0;
    auto& api = win_api();
    api.GetAdaptersAddresses = [](ULONG f, ULONG fl, PVOID r, PIP_ADAPTER_ADDRESSES a, PULONG size) -> ULONG {
        if (++calls == 1) {
            *size += 1;
            return ERROR_BUFFER_OVERFLOW;
        }
        return ::GetAdaptersAddresses(f, fl, r, a, size);
    };
    EXPECT_TRUE(monitor->interfaces());
    api.GetAdaptersAddresses = [](ULONG, ULONG, PVOID, PIP_ADAPTER_ADDRESSES, PULONG) -> ULONG {
        return ERROR_NOT_ENOUGH_MEMORY;
    };
    EXPECT_FALSE(monitor->interfaces());
    api = saved;

    static PIPINTERFACE_CHANGE_CALLBACK interface_cb = nullptr;
    static PUNICAST_IPADDRESS_CHANGE_CALLBACK address_cb = nullptr;
    static PVOID context = nullptr;
    api.NotifyIpInterfaceChange = [](ADDRESS_FAMILY, PIPINTERFACE_CHANGE_CALLBACK cb, PVOID ctx, BOOLEAN,
                                     HANDLE* h) -> DWORD {
        interface_cb = cb;
        context = ctx;
        *h = nullptr;
        return NO_ERROR;
    };
    api.NotifyUnicastIpAddressChange = [](ADDRESS_FAMILY, PUNICAST_IPADDRESS_CHANGE_CALLBACK cb, PVOID, BOOLEAN,
                                          HANDLE* h) -> DWORD {
        address_cb = cb;
        *h = nullptr;
        return NO_ERROR;
    };
    auto loop = make_event_loop();
    int changes = 0;
    ASSERT_TRUE(monitor->start(*loop, [&] {
        if (++changes == 2) {
            loop->stop();
        }
    }));
    interface_cb(context, nullptr, MibAddInstance);
    address_cb(context, nullptr, MibAddInstance);
    run(*loop);
    EXPECT_EQ(changes, 2);
    monitor->stop();
    api.NotifyUnicastIpAddressChange = [](ADDRESS_FAMILY, PUNICAST_IPADDRESS_CHANGE_CALLBACK, PVOID, BOOLEAN,
                                          HANDLE*) -> DWORD { return ERROR_NOT_SUPPORTED; };
    EXPECT_FALSE(monitor->start(*loop, [] {}));
    api = saved;
    ASSERT_TRUE(monitor->start(*loop, [] {}));
    monitor->stop();
}

TEST_F(Win, RegistryConfig)
{
    auto s = store();
    EXPECT_EQ(s.describe(), "HKCU\\" + to_utf8(key) + "\\Config");
    EXPECT_TRUE(s.check_trust());
    EXPECT_TRUE(s.read_config()->document.sections.empty());
    EXPECT_TRUE(s.read_targets()->document.sections.empty());
    EXPECT_TRUE(s.read_keys()->document.sections.empty());
    EXPECT_TRUE(s.read_secrets()->document.sections.empty());

    const auto* general = find_section("general");
    const auto* relay = find_section("relay");
    const auto* mac = find_section("mac");
    ASSERT_TRUE(s.set_config(*general, "", *find_key(*general, "listen"), "listen", {"9", "10 @ 1"}));
    ASSERT_TRUE(s.set_config(*general, "", *find_key(*general, "totp_window"), "totp_window", {"2"}));
    ASSERT_TRUE(s.set_config(*general, "", *find_key(*general, "rebind"), "rebind", {"no"}));
    ASSERT_TRUE(s.set_config(*general, "", *find_key(*general, "log_level"), "log_level", {"debug"}));
    ASSERT_TRUE(s.set_config(*relay, "", *find_key(*relay, "forward"), "forward", {}));
    ASSERT_TRUE(s.set_config(*mac, "02:00:00:00:00:01", *find_key(*mac, "shutdown_delay"), "shutdown_delay", {"5"}));
    const auto parsed = s.read_config();
    ASSERT_TRUE(parsed);
    ASSERT_TRUE(parsed->errors.empty());
    const auto loaded = load_config(parsed->document, all_modules());
    ASSERT_TRUE(loaded.errors.empty()) << loaded.errors[0].id;
    EXPECT_EQ(loaded.config.listen.size(), 2U);
    EXPECT_EQ(loaded.config.totp_window, 2U);
    EXPECT_FALSE(loaded.config.rebind);
    EXPECT_EQ(loaded.config.log_level, Level::debug);
    ASSERT_EQ(loaded.config.macs.size(), 1U);
    EXPECT_EQ(loaded.config.macs[0].shutdown_delay, 5U);
    ASSERT_TRUE(s.set_config(*general, "", *find_key(*general, "listen"), "listen", {}));

    // Wrong types and unknown entries.
    const wchar_t text[] = L"x";
    const DWORD number = 1;
    set_value(L"\\Config\\General", L"totp_window", REG_SZ, text, sizeof text);
    set_value(L"\\Config\\General", L"rebind", REG_BINARY, &number, sizeof number);
    set_value(L"\\Config\\General", L"unknown", REG_DWORD, &number, sizeof number);
    set_value(L"\\Config\\Other", L"x", REG_SZ, text, sizeof text);
    const auto bad = s.read_config();
    ASSERT_TRUE(bad);
    EXPECT_EQ(bad->errors.size(), 2U);
    EXPECT_EQ(bad->errors[0].id, "err_registry_type");
    const auto bad_load = load_config(bad->document, all_modules());
    EXPECT_FALSE(bad_load.errors.empty());

    auto& api = win_api();
    api.RegOpenKeyExW = [](HKEY, LPCWSTR, DWORD, REGSAM, PHKEY) -> LSTATUS { return ERROR_ACCESS_DENIED; };
    EXPECT_FALSE(s.read_config());
    EXPECT_FALSE(s.read_targets());
    EXPECT_FALSE(s.read_keys());
    EXPECT_FALSE(s.read_secrets());
    EXPECT_FALSE(s.check_trust());
    api = saved;
    api.RegCreateKeyExW = [](HKEY, LPCWSTR, DWORD, LPWSTR, DWORD, REGSAM, const LPSECURITY_ATTRIBUTES, PHKEY,
                             LPDWORD) -> LSTATUS { return ERROR_ACCESS_DENIED; };
    EXPECT_FALSE(s.set_config(*general, "", *find_key(*general, "rebind"), "rebind", {"yes"}));
    EXPECT_FALSE(s.write_targets({}));
    EXPECT_FALSE(s.write_keys({}));
    EXPECT_FALSE(s.write_secrets({}));
    auto loop = make_event_loop();
    EXPECT_FALSE(s.watch(*loop, [] {}));
    api = saved;
    api.RegSetValueExW = [](HKEY, LPCWSTR, DWORD, DWORD, const BYTE*, DWORD) -> LSTATUS { return ERROR_ACCESS_DENIED; };
    EXPECT_FALSE(s.set_config(*general, "", *find_key(*general, "rebind"), "rebind", {"yes"}));
    api = saved;
    api.RegDeleteValueW = [](HKEY, LPCWSTR) -> LSTATUS { return ERROR_ACCESS_DENIED; };
    EXPECT_FALSE(s.set_config(*general, "", *find_key(*general, "listen"), "listen", {}));
}

TEST_F(Win, RegistryTargetsKeysAndWatch)
{
    auto s = store();
    TargetMap targets{{"host", TargetGrant{{1, 2}, true}}, {"AA:BB:CC:DD:EE:FF", TargetGrant{{}, false}}};
    ASSERT_TRUE(s.write_targets(targets));
    EXPECT_EQ(load_targets(s.read_targets()->document).targets, targets);
    KeyMap keys;
    keys[3].secret = *parse_secret("MFRGGZDFMZTWQ2LK");
    keys[3].comment = "phone";
    keys[4].secret = *parse_secret("MFRGGZDFMZTWQ2LL");
    ASSERT_TRUE(s.write_keys(keys));
    const auto read = load_keys(s.read_keys()->document);
    ASSERT_TRUE(read.errors.empty());
    EXPECT_EQ(read.keys.at(3).secret, keys[3].secret);
    EXPECT_EQ(read.keys.at(3).comment, "phone");

    const DWORD number = 1;
    set_value(L"\\Targets\\host", L"odd", REG_BINARY, &number, sizeof number);
    set_value(L"\\Keys\\3", L"Other", REG_DWORD, &number, sizeof number);
    set_value(L"\\Keys\\4", L"Secret", REG_BINARY, &number, sizeof number); // not DPAPI data
    EXPECT_EQ(s.read_targets()->errors.size(), 1U);
    EXPECT_EQ(s.read_keys()->errors.size(), 2U);
    SecretMap secrets;
    secrets["api"] = Secret(std::vector<std::uint8_t>{0x61, 0x62});
    ASSERT_TRUE(s.write_secrets(secrets));
    const auto secrets_read = load_secrets(s.read_secrets()->document);
    ASSERT_TRUE(secrets_read.errors.empty());
    EXPECT_EQ(secrets_read.secrets.at("api"), secrets["api"]);
    set_value(L"\\Secrets\\api", L"Other", REG_DWORD, &number, sizeof number);
    set_value(L"\\Secrets\\bad", L"Value", REG_BINARY, &number, sizeof number); // not DPAPI data
    EXPECT_EQ(s.read_secrets()->errors.size(), 2U);

    auto& api = win_api();
    api.CryptProtectData = [](DATA_BLOB*, LPCWSTR, DATA_BLOB*, PVOID, CRYPTPROTECT_PROMPTSTRUCT*, DWORD,
                              DATA_BLOB*) -> BOOL { return FALSE; };
    EXPECT_FALSE(s.write_keys(keys));
    EXPECT_FALSE(s.write_secrets(secrets));
    api = saved;
    // The parent key is created, a key below it is not.
    static int creates = 0;
    creates = 0;
    api.RegCreateKeyExW = [](HKEY root, LPCWSTR path, DWORD r, LPWSTR c, DWORD o, REGSAM sam,
                             const LPSECURITY_ATTRIBUTES sa, PHKEY out, LPDWORD d) -> LSTATUS {
        if (++creates > 1) {
            return ERROR_ACCESS_DENIED;
        }
        return ::RegCreateKeyExW(root, path, r, c, o, sam, sa, out, d);
    };
    EXPECT_FALSE(s.write_keys(keys));
    creates = 0;
    EXPECT_FALSE(s.write_secrets(secrets));
    api = saved;
    api.RegSetValueExW = [](HKEY, LPCWSTR, DWORD, DWORD, const BYTE*, DWORD) -> LSTATUS { return ERROR_ACCESS_DENIED; };
    EXPECT_FALSE(s.write_targets(targets));
    api = saved;

    auto loop = make_event_loop();
    int changes = 0;
    ASSERT_TRUE(s.watch(*loop, [&] {
        ++changes;
        loop->stop();
    }));
    std::thread([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        auto other = store();
        (void)other.write_targets({});
    }).join();
    run(*loop);
    EXPECT_GE(changes, 1);

    api.RegisterWaitForSingleObject = [](PHANDLE, HANDLE, WAITORTIMERCALLBACK, PVOID, ULONG, ULONG) -> BOOL {
        return FALSE;
    };
    auto again = store();
    EXPECT_FALSE(again.watch(*loop, [] {}));
}

TEST_F(Win, RegistryTrust)
{
    auto s = store();
    ASSERT_TRUE(s.write_targets({}));
    EXPECT_TRUE(s.check_trust());
    auto strict = store({administrators_sid(), system_sid()});
    EXPECT_EQ(strict.check_trust().error().id, "err_not_trusted");
    auto& api = win_api();
    api.GetSecurityInfo = [](HANDLE, SE_OBJECT_TYPE, SECURITY_INFORMATION, PSID*, PSID*, PACL*, PACL*,
                             PSECURITY_DESCRIPTOR*) -> DWORD { return ERROR_ACCESS_DENIED; };
    EXPECT_EQ(s.check_trust().error().id, "err_registry");
    api = saved;

    // Null DACL, foreign writer, inherit-only and deny entries.
    BYTE everyone[SECURITY_MAX_SID_SIZE];
    DWORD size = sizeof everyone;
    CreateWellKnownSid(WinWorldSid, nullptr, everyone, &size);
    BYTE user_buffer[SECURITY_MAX_SID_SIZE];
    PSID user = nullptr;
    ConvertStringSidToSidW(current_user_sid().c_str(), &user);
    CopySid(sizeof user_buffer, user_buffer, user);
    LocalFree(user);
    const std::vector<std::wstring> trusted{current_user_sid()};
    EXPECT_FALSE(trusted_security(user_buffer, nullptr, trusted, KEY_SET_VALUE));
    BYTE acl_buffer[512];
    auto* acl = reinterpret_cast<PACL>(acl_buffer);
    InitializeAcl(acl, sizeof acl_buffer, ACL_REVISION);
    AddAccessDeniedAce(acl, ACL_REVISION, KEY_ALL_ACCESS, everyone);
    AddAccessAllowedAceEx(acl, ACL_REVISION, INHERIT_ONLY_ACE | OBJECT_INHERIT_ACE, KEY_ALL_ACCESS, everyone);
    AddAccessAllowedAce(acl, ACL_REVISION, KEY_READ, everyone);
    EXPECT_TRUE(trusted_security(user_buffer, acl, trusted, KEY_SET_VALUE));
    AddAccessAllowedAce(acl, ACL_REVISION, KEY_SET_VALUE, everyone);
    EXPECT_FALSE(trusted_security(user_buffer, acl, trusted, KEY_SET_VALUE));
    EXPECT_FALSE(trusted_security(everyone, acl, trusted, KEY_SET_VALUE));
    EXPECT_FALSE(trusted_security(nullptr, acl, trusted, KEY_SET_VALUE));

    api.OpenProcessToken = [](HANDLE, DWORD, PHANDLE) -> BOOL { return FALSE; };
    EXPECT_EQ(current_user_sid(), L"");
}

TEST_F(Win, RegKeyOwnership)
{
    HKEY raw = nullptr;
    RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_READ, nullptr, &raw, nullptr);
    RegKey a(raw);
    RegKey b(std::move(a));
    EXPECT_FALSE(a);
    RegKey c;
    c = std::move(b);
    c = std::move(c);
    EXPECT_TRUE(c);
    HKEY other = nullptr;
    RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_READ, nullptr, &other, nullptr);
    c = RegKey(other);
    RegCloseKey(c.release());
}

TEST_F(Win, HostControl)
{
    auto loop = make_event_loop();
    WindowsHostControl host(*loop);
    std::vector<std::string> results;
    shutdown_calls.clear();
    shutdown_result = ERROR_SHUTDOWN_IS_SCHEDULED;
    host.schedule(Action::shutdown, 60, "bye", [&](Status st) { results.push_back(st ? "ok" : "fail"); });
    shutdown_result = ERROR_ACCESS_DENIED;
    host.schedule(Action::restart, 0, "x", [&](Status st) { results.push_back(st ? "ok" : "fail"); });
    shutdown_result = ERROR_SUCCESS;
    abort_result = TRUE;
    host.cancel([&](Expected<bool> r) { results.push_back(r && *r ? "canceled" : "?"); });
    abort_result = FALSE;
    abort_error = ERROR_NO_SHUTDOWN_IN_PROGRESS;
    host.cancel([&](Expected<bool> r) { results.push_back(r && !*r ? "none" : "?"); });
    abort_error = ERROR_ACCESS_DENIED;
    host.cancel([&](Expected<bool> r) { results.push_back(!r ? "error" : "?"); });

    auto& api = win_api();
    api.OpenProcessToken = [](HANDLE, DWORD, PHANDLE) -> BOOL { return FALSE; };
    host.schedule(Action::shutdown, 1, "x", [&](Status st) { results.push_back(st ? "ok" : "fail"); });
    host.cancel([&](Expected<bool> r) { results.push_back(!r ? "error" : "?"); });
    api = saved;
    api.AdjustTokenPrivileges = [](HANDLE, BOOL, PTOKEN_PRIVILEGES, DWORD, PTOKEN_PRIVILEGES, PDWORD) -> BOOL {
        SetLastError(ERROR_NOT_ALL_ASSIGNED);
        return TRUE;
    };
    EXPECT_FALSE(enable_shutdown_privilege());
    api = saved;
    loop->post([&] { loop->stop(); });
    run(*loop);
    EXPECT_EQ(results, (std::vector<std::string>{"ok", "fail", "canceled", "none", "error", "fail", "error"}));
    ASSERT_GE(shutdown_calls.size(), 3U);
    EXPECT_EQ(shutdown_calls[0], L"bye/" + std::to_wstring(SHUTDOWN_POWEROFF | SHUTDOWN_FORCE_OTHERS));
    EXPECT_EQ(shutdown_calls[1], L"abort");
    abort_result = TRUE;
    abort_error = ERROR_SUCCESS;
}

TEST_F(Win, ProcessRunner)
{
    auto loop = make_event_loop();
    auto runner = make_process_runner(*loop);
    std::vector<ProcessResult> results;
    const auto collect = [&](ProcessResult r) {
        results.push_back(std::move(r));
        if (results.size() == 5) {
            loop->stop();
        }
    };
    runner->run_env({"cmd.exe", "/c", "echo %WOLNG_GREETING%"}, {"WOLNG_GREETING=hi"}, std::chrono::seconds(10),
                    collect);
    runner->run({"cmd.exe", "/c", "echo oops 1>&2 & exit 3"}, std::chrono::seconds(10), collect);
    runner->run({"C:\\nonexistent\\program.exe"}, std::chrono::seconds(10), collect);
    runner->run({"cmd.exe", "/c", "for /l %i in (1,1,3000) do @echo 01234567890123456789012345678901234567890"},
                std::chrono::seconds(30), collect);
    runner->run({"ping.exe", "-n", "10", "127.0.0.1"}, std::chrono::seconds(1), collect);
    run(*loop);
    ASSERT_EQ(results.size(), 5U);
    std::map<std::string, ProcessResult> by;
    for (auto& r : results) {
        by[r.start_error        ? "error"
           : r.timed_out        ? "timeout"
           : r.exit_code == 3   ? "exit3"
           : r.out.size() > 100 ? "big"
                                : "echo"] = r;
    }
    EXPECT_EQ(by["echo"].out, "hi\r\n");
    EXPECT_NE(by["exit3"].err.find("oops"), std::string::npos);
    EXPECT_EQ(by["big"].out.size(), 64U * 1024U);
    EXPECT_TRUE(by["timeout"].timed_out);
    EXPECT_EQ(by["error"].start_error->id, "err_process_start");
}

TEST_F(Win, ProcessRunnerRunAs)
{
    auto loop = make_event_loop();
    auto runner = make_process_runner(*loop);
    std::optional<ProcessResult> result;
    runner->run_as("alice", {"cmd.exe"}, std::chrono::seconds(5), [&](ProcessResult r) {
        result = std::move(r);
        loop->stop();
    });
    run(*loop);
    EXPECT_EQ(result->start_error->id, "err_run_as");
}

TEST_F(Win, ProcessRunnerEdges)
{
    auto loop = make_event_loop();
    auto runner = make_process_runner(*loop);
    std::optional<ProcessResult> result;
    const auto done = [&](ProcessResult r) {
        result = std::move(r);
        loop->stop();
    };
    // A grandchild keeps the pipes open: reading stops after the grace period.
    runner->run({"cmd.exe", "/c", "start /b ping.exe -n 6 127.0.0.1 >nul"}, std::chrono::seconds(20), done);
    run(*loop);
    ASSERT_TRUE(result);
    EXPECT_EQ(result->exit_code, 0);

    auto& api = win_api();
    api.CreateNamedPipeW = [](LPCWSTR, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, LPSECURITY_ATTRIBUTES) -> HANDLE {
        return INVALID_HANDLE_VALUE;
    };
    result.reset();
    runner->run({"cmd.exe", "/c", "exit"}, std::chrono::seconds(5), done);
    run(*loop);
    ASSERT_TRUE(result);
    EXPECT_TRUE(result->start_error);
    api = saved;

    api.RegisterWaitForSingleObject = [](PHANDLE, HANDLE, WAITORTIMERCALLBACK, PVOID, ULONG, ULONG) -> BOOL {
        return FALSE;
    };
    api.ReadFile = [](HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED) -> BOOL {
        SetLastError(ERROR_BROKEN_PIPE);
        return FALSE;
    };
    result.reset();
    runner->run({"cmd.exe", "/c", "exit 4"}, std::chrono::seconds(5), done);
    ASSERT_TRUE(result);
    EXPECT_EQ(result->exit_code, 4);
}

TEST_F(Win, CommandLineQuoting)
{
    EXPECT_EQ(windows_command_line({"a", "b c", ""}), "a \"b c\" \"\"");
    EXPECT_EQ(windows_command_line({"x\\\"y", "tail\\ q\\"}), "\"x\\\\\\\"y\" \"tail\\ q\\\\\"");
    EXPECT_EQ(windows_command_line({"plain\\path"}), "plain\\path");
}

TEST_F(Win, ServiceDispatcher)
{
    static LPHANDLER_FUNCTION_EX handler = nullptr;
    static std::vector<DWORD> states;
    static bool fail_register = false;
    states.clear();
    auto& api = win_api();
    api.StartServiceCtrlDispatcherW = [](const SERVICE_TABLE_ENTRYW* table) -> BOOL {
        table[0].lpServiceProc(0, nullptr);
        return TRUE;
    };
    api.RegisterServiceCtrlHandlerExW = [](LPCWSTR, LPHANDLER_FUNCTION_EX h, LPVOID) -> SERVICE_STATUS_HANDLE {
        handler = h;
        return fail_register ? nullptr : reinterpret_cast<SERVICE_STATUS_HANDLE>(1);
    };
    api.SetServiceStatus = [](SERVICE_STATUS_HANDLE, LPSERVICE_STATUS s) -> BOOL {
        states.push_back(s->dwCurrentState);
        return TRUE;
    };
    int stops = 0;
    const int rc = run_service([&](ServiceHost& host) {
        EXPECT_EQ(handler(SERVICE_CONTROL_STOP, 0, nullptr, nullptr), static_cast<DWORD>(NO_ERROR)); // no handler yet
        host.set_stop_handler([&] { ++stops; });
        host.ready();
        EXPECT_EQ(handler(SERVICE_CONTROL_INTERROGATE, 0, nullptr, nullptr), static_cast<DWORD>(NO_ERROR));
        EXPECT_EQ(handler(SERVICE_CONTROL_PAUSE, 0, nullptr, nullptr), static_cast<DWORD>(ERROR_CALL_NOT_IMPLEMENTED));
        EXPECT_EQ(handler(SERVICE_CONTROL_SHUTDOWN, 0, nullptr, nullptr), static_cast<DWORD>(NO_ERROR));
        host.stopping();
        return 3;
    });
    EXPECT_EQ(rc, 3);
    EXPECT_EQ(stops, 1);
    EXPECT_EQ(states.front(), static_cast<DWORD>(SERVICE_START_PENDING));
    EXPECT_EQ(states.back(), static_cast<DWORD>(SERVICE_STOPPED));

    fail_register = true;
    EXPECT_EQ(run_service([](ServiceHost&) { return 0; }), 1);
    fail_register = false;
    api.StartServiceCtrlDispatcherW = [](const SERVICE_TABLE_ENTRYW*) -> BOOL {
        SetLastError(ERROR_FAILED_SERVICE_CONTROLLER_CONNECT);
        return FALSE;
    };
    ::testing::internal::CaptureStderr();
    EXPECT_EQ(run_service([](ServiceHost&) { return 0; }), 1);
    EXPECT_NE(::testing::internal::GetCapturedStderr().find("1063"), std::string::npos);
}

TEST_F(Win, ConsoleStopEventLogAndMisc)
{
    static PHANDLER_ROUTINE routine = nullptr;
    auto& api = win_api();
    api.SetConsoleCtrlHandler = [](PHANDLER_ROUTINE r, BOOL) -> BOOL {
        routine = r;
        return TRUE;
    };
    auto loop = make_event_loop();
    int stops = 0;
    ASSERT_TRUE(install_stop_handlers(*loop, [&] { ++stops; }, [] {}));
    EXPECT_TRUE(routine(CTRL_C_EVENT));
    EXPECT_FALSE(routine(CTRL_LOGOFF_EVENT));
    EXPECT_EQ(stops, 1);
    api.SetConsoleCtrlHandler = [](PHANDLER_ROUTINE, BOOL) -> BOOL { return FALSE; };
    EXPECT_FALSE(install_stop_handlers(*loop, [] {}, [] {}));
    api = saved;

    static std::vector<std::pair<WORD, DWORD>> reported;
    api.RegisterEventSourceW = [](LPCWSTR, LPCWSTR) -> HANDLE { return nullptr; };
    api.ReportEventW = [](HANDLE, WORD type, WORD, DWORD id, PSID, WORD, DWORD, LPCWSTR*, LPVOID) -> BOOL {
        reported.push_back({type, id});
        return TRUE;
    };
    {
        auto sink = make_service_sink();
        sink->write(Event{"started", Level::info, {}});
        sink->write(Event{"rate_limited", Level::warn, {}});
        sink->write(Event{"action_failed", Level::error, {}});
    }
    api = saved;
    {
        auto real = make_service_sink(); // registers a real source handle
        (void)real;
    }
    ASSERT_EQ(reported.size(), 3U);
    EXPECT_EQ(reported[0], (std::pair<WORD, DWORD>{EVENTLOG_INFORMATION_TYPE, 1000}));
    EXPECT_EQ(reported[1].first, EVENTLOG_WARNING_TYPE);
    EXPECT_EQ(reported[2].first, EVENTLOG_ERROR_TYPE);

    EXPECT_TRUE(make_translator()->lookup("err_usage"));
    const auto en = make_message_table_translator(MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US));
    EXPECT_EQ(en->lookup("help_service"), builtin_text("help_service"));
    const auto de = make_message_table_translator(MAKELANGID(LANG_GERMAN, SUBLANG_GERMAN));
    EXPECT_EQ(de->lookup("err_key_missing"), "Schl\u00fcssel {1} gibt es nicht.");
    EXPECT_FALSE(de->lookup("no_such_id"));
    const auto at = make_message_table_translator(MAKELANGID(LANG_GERMAN, SUBLANG_GERMAN_AUSTRIAN));
    EXPECT_EQ(at->lookup("err_key_missing"), de->lookup("err_key_missing"));
    EXPECT_FALSE(make_message_table_translator(MAKELANGID(LANG_FRENCH, SUBLANG_FRENCH))->lookup("err_key_missing"));
    // Event log entries show their only insertion string (LOG-1).
    wchar_t* event = nullptr;
    ASSERT_GT(
        FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_HMODULE | FORMAT_MESSAGE_IGNORE_INSERTS,
                       nullptr, event_id("forward_failed"), MAKELANGID(LANG_GERMAN, SUBLANG_GERMAN),
                       reinterpret_cast<wchar_t*>(&event), 0, nullptr),
        0U);
    EXPECT_EQ(std::wstring(event), L"%1\r\n");
    LocalFree(event);
    (void)is_admin();
    api.CheckTokenMembership = [](HANDLE, PSID, PBOOL member) -> BOOL {
        *member = TRUE;
        return TRUE;
    };
    EXPECT_TRUE(is_admin());
    EXPECT_FALSE(host_name().empty());
    api.GetComputerNameExW = [](COMPUTER_NAME_FORMAT, LPWSTR, LPDWORD) -> BOOL { return FALSE; };
    EXPECT_EQ(host_name(), "localhost");
    api = saved;

    init_console();
    EXPECT_FALSE(command_line_args(0, nullptr).size() > 100);
    const char* original = std::getenv("APPDATA");
    const std::string saved_appdata = original != nullptr ? original : "";
    _putenv_s("APPDATA", "C:\\appdata");
    EXPECT_EQ(default_sender_config(), "C:\\appdata\\WOLng\\wolng.conf");
    _putenv_s("APPDATA", "");
    EXPECT_NE(default_sender_config().find("\\WOLng\\wolng.conf"), std::string::npos);
    _putenv_s("APPDATA", saved_appdata.c_str());

    _putenv_s("WOLNG_TEST_ROOT", "WOLngUnitStore");
    EXPECT_EQ(make_service_store()->describe(), "HKCU\\Software\\WOLngUnitStore\\Config");
    _putenv_s("WOLNG_TEST_ROOT", "");
    EXPECT_EQ(make_service_store()->describe(), "HKLM\\SOFTWARE\\WOLng\\Config");
    auto runner = make_process_runner(*loop);
    CaptureSink sink;
    Logger log(sink);
    EXPECT_NE(make_host_control(*loop, *runner, log), nullptr);
}

TEST_F(Win, PrivateFile)
{
    const auto path = (dir / "cfg" / "WOLng" / "wolng.conf").string();
    EXPECT_EQ(*read_private_file(path), "");
    ASSERT_TRUE(write_private_file(path, "[general]\n"));
    EXPECT_EQ(*read_private_file(path), "[general]\n");
    ASSERT_TRUE(write_private_file(path, "[general]\nkeyid = 1\n"));

    // Readable for everyone: refused (SD-4).
    PSECURITY_DESCRIPTOR sd = nullptr;
    ConvertStringSecurityDescriptorToSecurityDescriptorW(
        (L"D:P(A;;FA;;;" + current_user_sid() + L")(A;;FR;;;WD)").c_str(), SDDL_REVISION_1, &sd, nullptr);
    BOOL present = FALSE;
    BOOL defaulted = FALSE;
    PACL acl = nullptr;
    GetSecurityDescriptorDacl(sd, &present, &acl, &defaulted);
    std::wstring wide = to_wide(path);
    SetNamedSecurityInfoW(wide.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                          nullptr, nullptr, acl, nullptr);
    LocalFree(sd);
    const auto insecure = read_private_file(path);
    ASSERT_FALSE(insecure);
    EXPECT_EQ(insecure.error().id, "err_insecure_file");
    EXPECT_NE(insecure.error().args[1].find("icacls"), std::string::npos);
    EXPECT_EQ(read_private_file(dir.string()).error().id, "err_file");

    auto& api = win_api();
    api.CreateFileW = [](LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE) -> HANDLE {
        SetLastError(ERROR_ACCESS_DENIED);
        return INVALID_HANDLE_VALUE;
    };
    EXPECT_FALSE(write_private_file(path, "x"));
    api = saved;
    api.WriteFile = [](HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED) -> BOOL { return FALSE; };
    EXPECT_FALSE(write_private_file(path + "2", "x"));
    api = saved;
    api.MoveFileExW = [](LPCWSTR, LPCWSTR, DWORD) -> BOOL { return FALSE; };
    EXPECT_FALSE(write_private_file(path + "3", "x"));
    api = saved;
    api.OpenProcessToken = [](HANDLE, DWORD, PHANDLE) -> BOOL { return FALSE; };
    EXPECT_FALSE(write_private_file(path + "4", "x"));
}

TEST_F(Win, ModuleLoader)
{
    const auto module = std::filesystem::path(WOLNG_TEST_MODULE).make_preferred();
    const auto noentry = std::filesystem::path(WOLNG_TEST_MODULE_NOENTRY).make_preferred().string();
    const auto folder = module.parent_path().string();
    WindowsModuleLoader loader(folder, {administrators_sid(), system_sid(), current_user_sid()});
    EXPECT_EQ(loader.directory(), folder);
    const auto files = loader.files();
    ASSERT_TRUE(files);
    EXPECT_NE(std::find(files->begin(), files->end(), module.string()), files->end());
    EXPECT_NE(std::find(files->begin(), files->end(), noentry), files->end());

    const auto entry = loader.load(module.string());
    ASSERT_TRUE(entry);
    const auto* e = reinterpret_cast<const ModuleEntry* (*)()>(*entry)();
    EXPECT_STREQ(e->name, "test");
    FakeModuleHost host;
    EXPECT_EQ(e->create(host)->name(), "test");
    EXPECT_EQ(loader.load(noentry).error().id, "err_module_entry");
    EXPECT_EQ(loader.load(folder + "\\none.dll").error().id, "err_module_load");

    EXPECT_TRUE(loader.check_trust(folder + "\\none"));
    const auto temp = std::filesystem::temp_directory_path().string();
    EXPECT_TRUE(loader.check_trust(temp));
    WindowsModuleLoader strict(folder + "\\none", {system_sid()});
    EXPECT_EQ(strict.check_trust(temp).error().id, "err_not_trusted");
    ASSERT_TRUE(strict.files());
    EXPECT_TRUE(strict.files()->empty());

    auto& api = win_api();
    api.GetNamedSecurityInfoW = [](LPCWSTR, SE_OBJECT_TYPE, SECURITY_INFORMATION, PSID*, PSID*, PACL*, PACL*,
                                   PSECURITY_DESCRIPTOR*) -> DWORD { return ERROR_ACCESS_DENIED; };
    EXPECT_EQ(loader.check_trust(folder).error().id, "err_file");
    api.FindFirstFileW = [](LPCWSTR, LPWIN32_FIND_DATAW) -> HANDLE {
        SetLastError(ERROR_ACCESS_DENIED);
        return INVALID_HANDLE_VALUE;
    };
    EXPECT_EQ(loader.files().error().id, "err_file");
    api = saved;

    _putenv_s("WOLNG_TEST_MODULE_DIR", folder.c_str());
    EXPECT_EQ(make_module_loader()->directory(), folder);
    _putenv_s("WOLNG_TEST_MODULE_DIR", "");
    EXPECT_TRUE(make_module_loader()->directory().ends_with("\\WOLng\\modules"));
}

#endif
