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
#include "platform/windows/api.hpp"

#include <string>
#include <vector>

namespace wolng {

// Owns a registry key handle.
class RegKey {
public:
    RegKey() = default;
    explicit RegKey(HKEY key) : key_(key) {}
    RegKey(const RegKey&) = delete;
    RegKey& operator=(const RegKey&) = delete;
    RegKey(RegKey&& other) noexcept : key_(other.release()) {}
    RegKey& operator=(RegKey&& other) noexcept;
    ~RegKey();

    HKEY get() const { return key_; }
    explicit operator bool() const { return key_ != nullptr; }
    HKEY release();

private:
    HKEY key_ = nullptr;
};

// Registry store of Windows (CFG-1, CFG-3, KEY-2, KEY-6): <base>\Config, Targets, Keys and Secrets;
// keys and secrets encrypted with DPAPI in the machine context.
class RegistryStore final : public ServiceStore {
public:
    // trusted: SIDs (string form) that may own and write the base key (SEC-2).
    RegistryStore(HKEY root, std::wstring base, std::vector<std::wstring> trusted);
    ~RegistryStore() override;

    std::string describe() const override;
    Status check_trust() override;
    Expected<IniParse> read_config() override;
    Status set_config(const SectionInfo& section, const std::string& arg, const KeyInfo& key, const std::string& name,
                      const std::vector<std::string>& values) override;
    Expected<IniParse> read_targets() override;
    Status write_targets(const TargetMap& targets) override;
    Expected<IniParse> read_keys() override;
    Status write_keys(const KeyMap& keys) override;
    Expected<IniParse> read_secrets() override;
    Status write_secrets(const SecretMap& secrets) override;
    Status watch(EventLoop& loop, std::function<void()> on_change) override;

private:
    std::string location(const std::wstring& path) const;
    void rearm();

    HKEY root_;
    std::wstring base_;
    std::vector<std::wstring> trusted_;
    RegKey watch_key_;
    HANDLE watch_event_ = nullptr;
    HANDLE watch_wait_ = nullptr;
    EventLoop* loop_ = nullptr;
    std::function<void()> on_change_;
};

// Well-known SIDs of Administrators and SYSTEM, plus the current user (string form).
std::wstring administrators_sid();
std::wstring system_sid();
std::wstring current_user_sid();

// true if the security descriptor's owner is trusted and no other SID may write (mask) (SEC-2, SD-4).
bool trusted_security(PSID owner, PACL dacl, const std::vector<std::wstring>& trusted, ACCESS_MASK forbidden);

} // namespace wolng
