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

#include <string>
#include <vector>

namespace wolng {

// Module binaries of Windows (LOAD-1, LOAD-2): owned by and writable only for the trusted SIDs; files
// wolng-*.dll.
class WindowsModuleLoader final : public ModuleLoader {
public:
    WindowsModuleLoader(std::string directory, std::vector<std::wstring> trusted);

    const std::string& directory() const override { return directory_; }
    Status check_trust(const std::string& path) override;
    Expected<std::vector<std::string>> files() override;
    Expected<Entry> load(const std::string& path) override;

private:
    std::string directory_;
    std::vector<std::wstring> trusted_;
};

// TrustedInstaller, owner of system files.
std::wstring trusted_installer_sid();

} // namespace wolng
