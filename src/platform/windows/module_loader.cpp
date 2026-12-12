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

#include "platform/windows/module_loader.hpp"

#include "platform/windows/api.hpp"
#include "platform/windows/registry_store.hpp"

#include <algorithm>

namespace wolng {

WindowsModuleLoader::WindowsModuleLoader(std::string directory, std::vector<std::wstring> trusted)
    : directory_(std::move(directory)), trusted_(std::move(trusted))
{
}

Status WindowsModuleLoader::check_trust(const std::string& path)
{
    PSID owner = nullptr;
    PACL dacl = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    const DWORD rc = win_api().GetNamedSecurityInfoW(to_wide(path).c_str(), SE_FILE_OBJECT,
                                                     OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner,
                                                     nullptr, &dacl, nullptr, &sd);
    if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND) {
        return ok_status();
    }
    if (rc != ERROR_SUCCESS) {
        return make_error("err_file", {"GetNamedSecurityInfo", path, win_error_text(rc)});
    }
    const bool trusted =
        trusted_security(owner, dacl, trusted_,
                         FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_WRITE_EA | FILE_WRITE_ATTRIBUTES |
                             FILE_DELETE_CHILD | DELETE | WRITE_DAC | WRITE_OWNER | GENERIC_WRITE | GENERIC_ALL);
    LocalFree(sd);
    if (!trusted) {
        return make_error("err_not_trusted", {path});
    }
    return ok_status();
}

Expected<std::vector<std::string>> WindowsModuleLoader::files()
{
    std::vector<std::string> out;
    WIN32_FIND_DATAW data{};
    const HANDLE find = win_api().FindFirstFileW(to_wide(directory_ + "\\wolng-*.dll").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
            return out;
        }
        return make_error("err_file", {"FindFirstFile", directory_, win_error_text(error)});
    }
    do {
        out.push_back(directory_ + "\\" + to_utf8(data.cFileName));
    } while (FindNextFileW(find, &data));
    FindClose(find);
    std::sort(out.begin(), out.end());
    return out;
}

Expected<ModuleLoader::Entry> WindowsModuleLoader::load(const std::string& path)
{
    auto& api = win_api();
    const HMODULE module = api.LoadLibraryExW(to_wide(path).c_str(), nullptr,
                                              LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (module == nullptr) {
        return make_error("err_module_load", {path, win_error_text(GetLastError())});
    }
    const FARPROC symbol = api.GetProcAddress(module, "wolng_module_entry");
    if (symbol == nullptr) {
        FreeLibrary(module);
        return make_error("err_module_entry", {path});
    }
    return reinterpret_cast<Entry>(symbol);
}

std::wstring trusted_installer_sid()
{
    return L"S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464";
}

} // namespace wolng
