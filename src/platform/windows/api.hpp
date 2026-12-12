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

// clang-format off
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>
#include <windows.h>
#include <bcrypt.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <aclapi.h>
#include <dpapi.h>
#include <sddl.h>
#include <shellapi.h>
#include <shlobj.h>
// clang-format on

#include <string>

namespace wolng {

// Windows functions used by the platform layer; tests replace entries to reach error paths.
struct WinApi {
    decltype(&::BCryptOpenAlgorithmProvider) BCryptOpenAlgorithmProvider = &::BCryptOpenAlgorithmProvider;
    decltype(&::BCryptCloseAlgorithmProvider) BCryptCloseAlgorithmProvider = &::BCryptCloseAlgorithmProvider;
    decltype(&::BCryptHash) BCryptHash = &::BCryptHash;
    decltype(&::BCryptGenRandom) BCryptGenRandom = &::BCryptGenRandom;

    decltype(&::CreateIoCompletionPort) CreateIoCompletionPort = &::CreateIoCompletionPort;
    decltype(&::GetQueuedCompletionStatusEx) GetQueuedCompletionStatusEx = &::GetQueuedCompletionStatusEx;
    decltype(&::PostQueuedCompletionStatus) PostQueuedCompletionStatus = &::PostQueuedCompletionStatus;
    decltype(&::CreateThreadpoolTimer) CreateThreadpoolTimer = &::CreateThreadpoolTimer;
    decltype(&::RegisterWaitForSingleObject) RegisterWaitForSingleObject = &::RegisterWaitForSingleObject;

    decltype(&::WSASocketW) WSASocketW = &::WSASocketW;
    decltype(&::setsockopt) setsockopt = &::setsockopt;
    decltype(&::bind) bind = &::bind;
    decltype(&::getsockname) getsockname = &::getsockname;
    decltype(&::WSAIoctl) WSAIoctl = &::WSAIoctl;
    decltype(&::sendto) sendto = &::sendto;
    decltype(&::GetAddrInfoW) GetAddrInfoW = &::GetAddrInfoW;
    decltype(&::FreeAddrInfoW) FreeAddrInfoW = &::FreeAddrInfoW;
    decltype(&::GetAdaptersAddresses) GetAdaptersAddresses = &::GetAdaptersAddresses;
    decltype(&::NotifyIpInterfaceChange) NotifyIpInterfaceChange = &::NotifyIpInterfaceChange;
    decltype(&::NotifyUnicastIpAddressChange) NotifyUnicastIpAddressChange = &::NotifyUnicastIpAddressChange;
    decltype(&::ConvertInterfaceAliasToLuid) ConvertInterfaceAliasToLuid = &::ConvertInterfaceAliasToLuid;
    decltype(&::ConvertInterfaceLuidToIndex) ConvertInterfaceLuidToIndex = &::ConvertInterfaceLuidToIndex;

    decltype(&::RegCreateKeyExW) RegCreateKeyExW = &::RegCreateKeyExW;
    decltype(&::RegOpenKeyExW) RegOpenKeyExW = &::RegOpenKeyExW;
    decltype(&::RegEnumKeyExW) RegEnumKeyExW = &::RegEnumKeyExW;
    decltype(&::RegEnumValueW) RegEnumValueW = &::RegEnumValueW;
    decltype(&::RegQueryValueExW) RegQueryValueExW = &::RegQueryValueExW;
    decltype(&::RegSetValueExW) RegSetValueExW = &::RegSetValueExW;
    decltype(&::RegDeleteValueW) RegDeleteValueW = &::RegDeleteValueW;
    decltype(&::RegDeleteTreeW) RegDeleteTreeW = &::RegDeleteTreeW;
    decltype(&::RegNotifyChangeKeyValue) RegNotifyChangeKeyValue = &::RegNotifyChangeKeyValue;
    decltype(&::GetSecurityInfo) GetSecurityInfo = &::GetSecurityInfo;
    decltype(&::CreateWellKnownSid) CreateWellKnownSid = &::CreateWellKnownSid;
    decltype(&::GetNamedSecurityInfoW) GetNamedSecurityInfoW = &::GetNamedSecurityInfoW;
    decltype(&::SetNamedSecurityInfoW) SetNamedSecurityInfoW = &::SetNamedSecurityInfoW;
    decltype(&::CryptProtectData) CryptProtectData = &::CryptProtectData;
    decltype(&::CryptUnprotectData) CryptUnprotectData = &::CryptUnprotectData;

    decltype(&::CreateFileW) CreateFileW = &::CreateFileW;
    decltype(&::ReadFile) ReadFile = &::ReadFile;
    decltype(&::WriteFile) WriteFile = &::WriteFile;
    decltype(&::FlushFileBuffers) FlushFileBuffers = &::FlushFileBuffers;
    decltype(&::MoveFileExW) MoveFileExW = &::MoveFileExW;
    decltype(&::CreateDirectoryW) CreateDirectoryW = &::CreateDirectoryW;

    decltype(&::OpenProcessToken) OpenProcessToken = &::OpenProcessToken;
    decltype(&::LookupPrivilegeValueW) LookupPrivilegeValueW = &::LookupPrivilegeValueW;
    decltype(&::AdjustTokenPrivileges) AdjustTokenPrivileges = &::AdjustTokenPrivileges;
    decltype(&::InitiateShutdownW) InitiateShutdownW = &::InitiateShutdownW;
    decltype(&::AbortSystemShutdownW) AbortSystemShutdownW = &::AbortSystemShutdownW;
    decltype(&::CheckTokenMembership) CheckTokenMembership = &::CheckTokenMembership;
    decltype(&::GetComputerNameExW) GetComputerNameExW = &::GetComputerNameExW;

    decltype(&::StartServiceCtrlDispatcherW) StartServiceCtrlDispatcherW = &::StartServiceCtrlDispatcherW;
    decltype(&::RegisterServiceCtrlHandlerExW) RegisterServiceCtrlHandlerExW = &::RegisterServiceCtrlHandlerExW;
    decltype(&::SetServiceStatus) SetServiceStatus = &::SetServiceStatus;
    decltype(&::RegisterEventSourceW) RegisterEventSourceW = &::RegisterEventSourceW;
    decltype(&::ReportEventW) ReportEventW = &::ReportEventW;
    decltype(&::SetConsoleCtrlHandler) SetConsoleCtrlHandler = &::SetConsoleCtrlHandler;

    decltype(&::CreateNamedPipeW) CreateNamedPipeW = &::CreateNamedPipeW;
    decltype(&::WaitNamedPipeW) WaitNamedPipeW = &::WaitNamedPipeW;
    decltype(&::CreateProcessW) CreateProcessW = &::CreateProcessW;
    decltype(&::TerminateProcess) TerminateProcess = &::TerminateProcess;
    decltype(&::GetExitCodeProcess) GetExitCodeProcess = &::GetExitCodeProcess;

    decltype(&::FindFirstFileW) FindFirstFileW = &::FindFirstFileW;
    decltype(&::LoadLibraryExW) LoadLibraryExW = &::LoadLibraryExW;
    decltype(&::GetProcAddress) GetProcAddress = &::GetProcAddress;

    decltype(&::CoCreateInstance) CoCreateInstance = &::CoCreateInstance;
};

WinApi& win_api();

std::wstring to_wide(const std::string& utf8);
std::string to_utf8(const std::wstring& wide);
std::string to_utf8(const wchar_t* wide);

// FormatMessageW text of a Win32 error code.
std::string win_error_text(DWORD error);

// WSAStartup once per process.
void ensure_winsock();

} // namespace wolng
