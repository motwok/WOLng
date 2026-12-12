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

#include "service/module_loading.hpp"

#include <algorithm>
#include <cstring>

namespace wolng {

namespace {

std::string file_name(const std::string& path)
{
    const auto slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

} // namespace

LoadedModules load_modules(ModuleLoader& loader, const std::vector<std::string>& builtin, Logger& log)
{
    LoadedModules out;
    const auto insecure = [&](const Error& error) {
        log.write(Event{"module_dir_insecure", Level::error, {}}
                      .add("directory", loader.directory())
                      .add("error", render(nullptr, error)));
        return out;
    };
    auto trust = loader.check_trust(loader.directory());
    if (!trust) {
        return insecure(trust.error());
    }
    auto files = loader.files();
    if (!files) {
        return insecure(files.error());
    }
    for (const auto& path : *files) {
        trust = loader.check_trust(path);
        if (!trust) {
            return insecure(trust.error());
        }
    }
    std::vector<std::string> names = builtin;
    for (const auto& path : *files) {
        const auto skip = [&](const char* reason, Error error) {
            log.write(Event{"module_skipped", Level::warn, {}}
                          .add("file", file_name(path))
                          .add("reason", reason)
                          .add("error", render(nullptr, error)));
            out.infos.push_back(ModuleInfo{file_name(path), std::string(), std::move(error)});
        };
        auto entry_fn = loader.load(path);
        if (!entry_fn) {
            skip(entry_fn.error().id == "err_module_entry" ? "no_entry" : "load_failed", entry_fn.error());
            continue;
        }
        const auto* entry = reinterpret_cast<const ModuleEntry* (*)()>(*entry_fn)();
        if (entry->abi != module_abi) {
            skip("abi", make_error("err_module_abi", {path, std::to_string(entry->abi), std::to_string(module_abi)}));
            continue;
        }
        if (std::strcmp(entry->release, version_string) != 0) {
            skip("release", make_error("err_module_release", {path, entry->release, version_string}));
            continue;
        }
        if (std::find(names.begin(), names.end(), entry->name) != names.end()) {
            skip("duplicate", make_error("err_module_duplicate", {path, entry->name}));
            continue;
        }
        names.emplace_back(entry->name);
        out.factories.push_back(entry->create);
        out.infos.push_back(ModuleInfo{entry->name, entry->release, std::nullopt});
        log.write(Event{"module_loaded", Level::info, {}}
                      .add("name", entry->name)
                      .add("version", entry->release)
                      .add("priority", std::to_string(default_priority(entry->name))));
    }
    return out;
}

} // namespace wolng
