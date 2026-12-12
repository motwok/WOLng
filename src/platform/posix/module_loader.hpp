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
