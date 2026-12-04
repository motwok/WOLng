// SPDX-License-Identifier: AGPL-3.0-or-later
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
