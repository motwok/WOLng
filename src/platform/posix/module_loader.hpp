// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "platform/platform.hpp"

#include <sys/types.h>

#include <string>

namespace wolng {

// Module binaries of Linux and macOS (LOAD-1, LOAD-2): owned by root or the trusted owner, not writable by
// others; files <prefix>*<suffix>.
class PosixModuleLoader final : public ModuleLoader {
public:
    PosixModuleLoader(std::string directory, uid_t trusted_owner, std::string prefix, std::string suffix);

    const std::string& directory() const override { return directory_; }
    Status check_trust(const std::string& path) override;
    Expected<std::vector<std::string>> files() override;
    Expected<Entry> load(const std::string& path) override;

private:
    std::string directory_;
    uid_t trusted_owner_;
    std::string prefix_;
    std::string suffix_;
};

} // namespace wolng
