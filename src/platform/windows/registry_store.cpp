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

#include "platform/windows/registry_store.hpp"

#include "core/base32.hpp"
#include "core/secret.hpp"
#include "core/text.hpp"

#include <algorithm>

namespace wolng {

namespace {

constexpr ACCESS_MASK registry_write =
    KEY_SET_VALUE | KEY_CREATE_SUB_KEY | WRITE_DAC | WRITE_OWNER | DELETE | GENERIC_WRITE | GENERIC_ALL;

Error reg_error(const char* what, const std::string& path, LSTATUS rc)
{
    return make_error("err_registry", {what, path, win_error_text(static_cast<DWORD>(rc))});
}

struct RegValue {
    std::wstring name;
    DWORD type = 0;
    std::vector<std::uint8_t> data;
};

// ERROR_FILE_NOT_FOUND leaves the key empty without an error.
LSTATUS open_key(HKEY root, const std::wstring& path, REGSAM access, RegKey& out)
{
    HKEY key = nullptr;
    const LSTATUS rc = win_api().RegOpenKeyExW(root, path.c_str(), 0, access, &key);
    if (rc == ERROR_SUCCESS) {
        out = RegKey(key);
    }
    return rc == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : rc;
}

LSTATUS create_key(HKEY root, const std::wstring& path, RegKey& out)
{
    HKEY key = nullptr;
    const LSTATUS rc =
        win_api().RegCreateKeyExW(root, path.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key, nullptr);
    if (rc == ERROR_SUCCESS) {
        out = RegKey(key);
    }
    return rc;
}

std::vector<std::wstring> subkeys(HKEY key)
{
    std::vector<std::wstring> out;
    for (DWORD i = 0;; ++i) {
        wchar_t name[256];
        DWORD length = 256;
        if (win_api().RegEnumKeyExW(key, i, name, &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
            return out;
        }
        out.emplace_back(name, length);
    }
}

std::vector<RegValue> values(HKEY key)
{
    std::vector<RegValue> out;
    for (DWORD i = 0;; ++i) {
        wchar_t name[256];
        DWORD length = 256;
        DWORD type = 0;
        DWORD size = 0;
        if (win_api().RegEnumValueW(key, i, name, &length, nullptr, &type, nullptr, &size) != ERROR_SUCCESS) {
            return out;
        }
        RegValue v{std::wstring(name, length), type, std::vector<std::uint8_t>(size)};
        DWORD read = size;
        win_api().RegQueryValueExW(key, v.name.c_str(), nullptr, nullptr, v.data.data(), &read);
        v.data.resize(read);
        out.push_back(std::move(v));
    }
}

std::vector<std::string> strings_of(const RegValue& v)
{
    std::vector<std::string> out;
    const auto* text = reinterpret_cast<const wchar_t*>(v.data.data());
    const std::size_t count = v.data.size() / sizeof(wchar_t);
    std::size_t start = 0;
    for (std::size_t i = 0; i <= count; ++i) {
        if (i == count || text[i] == L'\0') {
            if (i > start) {
                out.push_back(to_utf8(std::wstring(text + start, i - start)));
            } else if (v.type != REG_MULTI_SZ && out.empty()) {
                out.emplace_back();
            }
            if (v.type != REG_MULTI_SZ) {
                return out;
            }
            start = i + 1;
        }
    }
    return out;
}

DWORD dword_of(const RegValue& v)
{
    DWORD d = 0;
    std::memcpy(&d, v.data.data(), std::min<std::size_t>(sizeof d, v.data.size()));
    return d;
}

// Values of a key as INI entries; a type that does not fit the schema is an error.
void read_values(HKEY key, const std::string& where, const SectionInfo* info, IniSection& section,
                 std::vector<Error>& errors)
{
    for (const auto& v : values(key)) {
        const auto name = to_utf8(v.name);
        const auto location = where + "\\" + name;
        const KeyInfo* k = info == nullptr ? nullptr : find_key(*info, name);
        DWORD expected = v.type;
        if (k != nullptr) {
            expected = k->list ? REG_MULTI_SZ
                               : (k->type == KeyType::uinteger || k->type == KeyType::boolean ? REG_DWORD : REG_SZ);
        }
        if (v.type != expected || (v.type == REG_DWORD && v.data.size() != sizeof(DWORD)) ||
            (v.type != REG_SZ && v.type != REG_MULTI_SZ && v.type != REG_DWORD)) {
            errors.push_back(make_error("err_registry_type", {location}));
            continue;
        }
        if (v.type == REG_DWORD) {
            section.entries.push_back({name, std::to_string(dword_of(v)), location});
            continue;
        }
        for (auto& s : strings_of(v)) {
            section.entries.push_back({name, std::move(s), location});
        }
    }
}

LSTATUS set_strings(HKEY key, const std::wstring& name, const std::vector<std::string>& list, DWORD type)
{
    std::wstring data;
    for (const auto& s : list) {
        data += to_wide(s);
        data.push_back(L'\0');
    }
    if (type == REG_MULTI_SZ || data.empty()) {
        data.push_back(L'\0');
    }
    return win_api().RegSetValueExW(key, name.c_str(), 0, type, reinterpret_cast<const BYTE*>(data.data()),
                                    static_cast<DWORD>(data.size() * sizeof(wchar_t)));
}

LSTATUS set_dword(HKEY key, const std::wstring& name, DWORD value)
{
    return win_api().RegSetValueExW(key, name.c_str(), 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value),
                                    sizeof value);
}

std::wstring sid_string(PSID sid)
{
    wchar_t* text = nullptr;
    if (sid == nullptr || !ConvertSidToStringSidW(sid, &text)) {
        return {};
    }
    std::wstring out(text);
    LocalFree(text);
    return out;
}

std::wstring well_known(WELL_KNOWN_SID_TYPE type)
{
    BYTE buffer[SECURITY_MAX_SID_SIZE];
    DWORD size = sizeof buffer;
    CreateWellKnownSid(type, nullptr, buffer, &size);
    return sid_string(buffer);
}

} // namespace

RegKey& RegKey::operator=(RegKey&& other) noexcept
{
    if (this != &other) {
        if (key_ != nullptr) {
            RegCloseKey(key_);
        }
        key_ = other.release();
    }
    return *this;
}

RegKey::~RegKey()
{
    if (key_ != nullptr) {
        RegCloseKey(key_);
    }
}

HKEY RegKey::release()
{
    HKEY k = key_;
    key_ = nullptr;
    return k;
}

std::wstring administrators_sid()
{
    return well_known(WinBuiltinAdministratorsSid);
}

std::wstring system_sid()
{
    return well_known(WinLocalSystemSid);
}

std::wstring current_user_sid()
{
    HANDLE token = nullptr;
    if (!win_api().OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return {};
    }
    BYTE buffer[512];
    DWORD size = 0;
    std::wstring out;
    if (GetTokenInformation(token, TokenUser, buffer, sizeof buffer, &size)) {
        out = sid_string(reinterpret_cast<TOKEN_USER*>(buffer)->User.Sid);
    }
    CloseHandle(token);
    return out;
}

bool trusted_security(PSID owner, PACL dacl, const std::vector<std::wstring>& trusted, ACCESS_MASK forbidden)
{
    const auto is_trusted = [&trusted](PSID sid) {
        return std::find(trusted.begin(), trusted.end(), sid_string(sid)) != trusted.end();
    };
    if (!is_trusted(owner) || dacl == nullptr) {
        return false;
    }
    for (DWORD i = 0; i < dacl->AceCount; ++i) {
        void* ace = nullptr;
        GetAce(dacl, i, &ace);
        const auto* header = static_cast<ACE_HEADER*>(ace);
        if (header->AceType != ACCESS_ALLOWED_ACE_TYPE || (header->AceFlags & INHERIT_ONLY_ACE) != 0) {
            continue;
        }
        const auto* allowed = static_cast<ACCESS_ALLOWED_ACE*>(ace);
        if ((allowed->Mask & forbidden) != 0 && !is_trusted(const_cast<DWORD*>(&allowed->SidStart))) {
            return false;
        }
    }
    return true;
}

RegistryStore::RegistryStore(HKEY root, std::wstring base, std::vector<std::wstring> trusted)
    : root_(root), base_(std::move(base)), trusted_(std::move(trusted))
{
}

RegistryStore::~RegistryStore()
{
    if (watch_wait_ != nullptr) {
        UnregisterWaitEx(watch_wait_, INVALID_HANDLE_VALUE);
    }
    if (watch_event_ != nullptr) {
        CloseHandle(watch_event_);
    }
}

std::string RegistryStore::location(const std::wstring& path) const
{
    return (root_ == HKEY_LOCAL_MACHINE ? "HKLM\\" : "HKCU\\") + to_utf8(path);
}

std::string RegistryStore::describe() const
{
    return location(base_ + L"\\Config");
}

Status RegistryStore::check_trust()
{
    RegKey key;
    LSTATUS rc = open_key(root_, base_, READ_CONTROL, key);
    if (rc != ERROR_SUCCESS) {
        return reg_error("RegOpenKeyEx", location(base_), rc);
    }
    if (!key) {
        return ok_status();
    }
    PSID owner = nullptr;
    PACL dacl = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    rc = static_cast<LSTATUS>(win_api().GetSecurityInfo(key.get(), SE_REGISTRY_KEY,
                                                        OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner,
                                                        nullptr, &dacl, nullptr, &sd));
    if (rc != ERROR_SUCCESS) {
        return reg_error("GetSecurityInfo", location(base_), rc);
    }
    const bool ok = trusted_security(owner, dacl, trusted_, registry_write);
    LocalFree(sd);
    return ok ? ok_status() : Status(make_error("err_not_trusted", {location(base_)}));
}

Expected<IniParse> RegistryStore::read_config()
{
    IniParse result;
    const auto path = base_ + L"\\Config";
    RegKey config;
    const LSTATUS rc = open_key(root_, path, KEY_READ, config);
    if (rc != ERROR_SUCCESS) {
        return reg_error("RegOpenKeyEx", location(path), rc);
    }
    if (!config) {
        return result;
    }
    for (const auto& sub : subkeys(config.get())) {
        const auto sub_name = to_utf8(sub);
        const SectionInfo* info = nullptr;
        for (const auto& s : config_schema()) {
            if (iequals(s.registry_name, sub_name)) {
                info = &s;
            }
        }
        const auto where = location(path + L"\\" + sub);
        RegKey key;
        open_key(config.get(), sub, KEY_READ, key);
        if (info == nullptr) {
            result.document.add_section(to_lower(sub_name)).location = where;
            continue;
        }
        if (info->arg == ArgKind::none) {
            auto& section = result.document.add_section(std::string(info->name));
            section.location = where;
            read_values(key.get(), where, info, section, result.errors);
            continue;
        }
        for (const auto& arg : subkeys(key.get())) {
            RegKey item;
            open_key(key.get(), arg, KEY_READ, item);
            auto& section = result.document.add_section(std::string(info->name), to_utf8(arg));
            section.location = where + "\\" + to_utf8(arg);
            read_values(item.get(), section.location, info, section, result.errors);
        }
    }
    return result;
}

Status RegistryStore::set_config(const SectionInfo& section, const std::string& arg, const KeyInfo& key,
                                 const std::string& key_name, const std::vector<std::string>& values)
{
    std::wstring path =
        base_ + L"\\Config\\" + std::wstring(section.registry_name.begin(), section.registry_name.end());
    if (!arg.empty()) {
        const auto mac = parse_mac(arg);
        path += L"\\" + to_wide(mac ? format_mac_dashes(*mac) : arg);
    }
    RegKey k;
    LSTATUS rc = create_key(root_, path, k);
    if (rc != ERROR_SUCCESS) {
        return reg_error("RegCreateKeyEx", location(path), rc);
    }
    const auto name = to_wide(key_name);
    if (values.empty()) {
        rc = win_api().RegDeleteValueW(k.get(), name.c_str());
        rc = rc == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : rc;
    } else if (key.list) {
        rc = set_strings(k.get(), name, values, REG_MULTI_SZ);
    } else if (key.type == KeyType::uinteger) {
        rc = set_dword(k.get(), name, static_cast<DWORD>(*parse_uint(values[0], 0xFFFFFFFF)));
    } else if (key.type == KeyType::boolean) {
        rc = set_dword(k.get(), name, *parse_bool(values[0]) ? 1 : 0);
    } else {
        rc = set_strings(k.get(), name, values, REG_SZ);
    }
    return rc == ERROR_SUCCESS ? ok_status() : Status(reg_error("RegSetValueEx", location(path), rc));
}

Expected<IniParse> RegistryStore::read_targets()
{
    IniParse result;
    const auto path = base_ + L"\\Targets";
    RegKey targets;
    const LSTATUS rc = open_key(root_, path, KEY_READ, targets);
    if (rc != ERROR_SUCCESS) {
        return reg_error("RegOpenKeyEx", location(path), rc);
    }
    if (!targets) {
        return result;
    }
    for (const auto& id : subkeys(targets.get())) {
        RegKey key;
        open_key(targets.get(), id, KEY_READ, key);
        auto& section = result.document.add_section("target", to_utf8(id));
        section.location = location(path + L"\\" + id);
        for (const auto& v : values(key.get())) {
            const auto name = to_utf8(v.name);
            const auto where = section.location + "\\" + name;
            if (v.type == REG_DWORD && v.data.size() == sizeof(DWORD)) {
                section.entries.push_back({name, std::to_string(dword_of(v)), where});
            } else if (v.type == REG_MULTI_SZ || v.type == REG_SZ) {
                for (auto& s : strings_of(v)) {
                    section.entries.push_back({name, std::move(s), where});
                }
            } else {
                result.errors.push_back(make_error("err_registry_type", {where}));
            }
        }
    }
    return result;
}

Status RegistryStore::write_targets(const TargetMap& targets)
{
    const auto path = base_ + L"\\Targets";
    RegKey parent;
    LSTATUS rc = create_key(root_, path, parent);
    if (rc == ERROR_SUCCESS) {
        rc = win_api().RegDeleteTreeW(parent.get(), nullptr);
    }
    for (auto it = targets.begin(); rc == ERROR_SUCCESS && it != targets.end(); ++it) {
        RegKey key;
        rc = create_key(parent.get(), to_wide(it->first), key);
        std::vector<std::string> ids;
        for (auto k : it->second.keyids) {
            ids.push_back(std::to_string(k));
        }
        if (rc == ERROR_SUCCESS) {
            rc = set_strings(key.get(), L"keyids", ids, REG_MULTI_SZ);
        }
        if (rc == ERROR_SUCCESS) {
            rc = set_dword(key.get(), L"start_without_totp", it->second.start_without_totp ? 1 : 0);
        }
    }
    return rc == ERROR_SUCCESS ? ok_status() : Status(reg_error("RegSetValueEx", location(path), rc));
}

Expected<IniParse> RegistryStore::read_keys()
{
    IniParse result;
    const auto path = base_ + L"\\Keys";
    RegKey keys;
    const LSTATUS rc = open_key(root_, path, KEY_READ, keys);
    if (rc != ERROR_SUCCESS) {
        return reg_error("RegOpenKeyEx", location(path), rc);
    }
    if (!keys) {
        return result;
    }
    for (const auto& id : subkeys(keys.get())) {
        RegKey key;
        open_key(keys.get(), id, KEY_READ, key);
        auto& section = result.document.add_section("key", to_utf8(id));
        section.location = location(path + L"\\" + id);
        for (auto& v : values(key.get())) {
            const auto where = section.location + "\\" + to_utf8(v.name);
            if (v.name == L"Comment" && v.type == REG_SZ) {
                section.entries.push_back({"comment", strings_of(v).front(), where});
                continue;
            }
            if (v.name != L"Secret" || v.type != REG_BINARY) {
                result.errors.push_back(make_error("err_registry_type", {where}));
                continue;
            }
            DATA_BLOB in{static_cast<DWORD>(v.data.size()), v.data.data()};
            DATA_BLOB out{};
            if (!win_api().CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                                              &out)) {
                result.errors.push_back(make_error("err_registry_decrypt", {where}));
                continue;
            }
            section.entries.push_back(
                {"secret", base32_encode(std::span<const std::uint8_t>(out.pbData, out.cbData)), where});
            secure_zero(out.pbData, out.cbData);
            LocalFree(out.pbData);
        }
    }
    return result;
}

Status RegistryStore::write_keys(const KeyMap& keys)
{
    const auto path = base_ + L"\\Keys";
    RegKey parent;
    LSTATUS rc = create_key(root_, path, parent);
    if (rc == ERROR_SUCCESS) {
        rc = win_api().RegDeleteTreeW(parent.get(), nullptr);
    }
    for (auto it = keys.begin(); rc == ERROR_SUCCESS && it != keys.end(); ++it) {
        RegKey key;
        rc = create_key(parent.get(), std::to_wstring(it->first), key);
        if (rc != ERROR_SUCCESS) {
            break;
        }
        const auto bytes = it->second.secret.bytes();
        DATA_BLOB in{static_cast<DWORD>(bytes.size()), const_cast<BYTE*>(bytes.data())};
        DATA_BLOB out{};
        if (!win_api().CryptProtectData(&in, L"WOLng", nullptr, nullptr, nullptr,
                                        CRYPTPROTECT_LOCAL_MACHINE | CRYPTPROTECT_UI_FORBIDDEN, &out)) {
            rc = static_cast<LSTATUS>(GetLastError());
            break;
        }
        rc = win_api().RegSetValueExW(key.get(), L"Secret", 0, REG_BINARY, out.pbData, out.cbData);
        LocalFree(out.pbData);
        if (rc == ERROR_SUCCESS) {
            rc = set_strings(key.get(), L"Comment", {it->second.comment}, REG_SZ);
        }
    }
    return rc == ERROR_SUCCESS ? ok_status() : Status(reg_error("RegSetValueEx", location(path), rc));
}

Expected<IniParse> RegistryStore::read_secrets()
{
    IniParse result;
    const auto path = base_ + L"\\Secrets";
    RegKey secrets;
    const LSTATUS rc = open_key(root_, path, KEY_READ, secrets);
    if (rc != ERROR_SUCCESS) {
        return reg_error("RegOpenKeyEx", location(path), rc);
    }
    if (!secrets) {
        return result;
    }
    for (const auto& name : subkeys(secrets.get())) {
        RegKey key;
        open_key(secrets.get(), name, KEY_READ, key);
        auto& section = result.document.add_section("secret", to_utf8(name));
        section.location = location(path + L"\\" + name);
        for (auto& v : values(key.get())) {
            const auto where = section.location + "\\" + to_utf8(v.name);
            if (v.name != L"Value" || v.type != REG_BINARY) {
                result.errors.push_back(make_error("err_registry_type", {where}));
                continue;
            }
            DATA_BLOB in{static_cast<DWORD>(v.data.size()), v.data.data()};
            DATA_BLOB out{};
            if (!win_api().CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                                              &out)) {
                result.errors.push_back(make_error("err_registry_decrypt", {where}));
                continue;
            }
            section.entries.push_back(
                {"value", std::string(reinterpret_cast<const char*>(out.pbData), out.cbData), where});
            secure_zero(out.pbData, out.cbData);
            LocalFree(out.pbData);
        }
    }
    return result;
}

Status RegistryStore::write_secrets(const SecretMap& secrets)
{
    const auto path = base_ + L"\\Secrets";
    RegKey parent;
    LSTATUS rc = create_key(root_, path, parent);
    if (rc == ERROR_SUCCESS) {
        rc = win_api().RegDeleteTreeW(parent.get(), nullptr);
    }
    for (auto it = secrets.begin(); rc == ERROR_SUCCESS && it != secrets.end(); ++it) {
        RegKey key;
        rc = create_key(parent.get(), to_wide(it->first), key);
        if (rc != ERROR_SUCCESS) {
            break;
        }
        const auto bytes = it->second.bytes();
        DATA_BLOB in{static_cast<DWORD>(bytes.size()), const_cast<BYTE*>(bytes.data())};
        DATA_BLOB out{};
        if (!win_api().CryptProtectData(&in, L"WOLng", nullptr, nullptr, nullptr,
                                        CRYPTPROTECT_LOCAL_MACHINE | CRYPTPROTECT_UI_FORBIDDEN, &out)) {
            rc = static_cast<LSTATUS>(GetLastError());
            break;
        }
        rc = win_api().RegSetValueExW(key.get(), L"Value", 0, REG_BINARY, out.pbData, out.cbData);
        LocalFree(out.pbData);
    }
    return rc == ERROR_SUCCESS ? ok_status() : Status(reg_error("RegSetValueEx", location(path), rc));
}

void RegistryStore::rearm()
{
    win_api().RegNotifyChangeKeyValue(watch_key_.get(), TRUE,
                                      REG_NOTIFY_CHANGE_NAME | REG_NOTIFY_CHANGE_LAST_SET | REG_NOTIFY_THREAD_AGNOSTIC,
                                      watch_event_, TRUE);
}

Status RegistryStore::watch(EventLoop& loop, std::function<void()> on_change)
{
    loop_ = &loop;
    on_change_ = std::move(on_change);
    HKEY key = nullptr;
    LSTATUS rc = win_api().RegCreateKeyExW(root_, base_.c_str(), 0, nullptr, 0, KEY_NOTIFY, nullptr, &key, nullptr);
    if (rc != ERROR_SUCCESS) {
        return reg_error("RegCreateKeyEx", location(base_), rc);
    }
    watch_key_ = RegKey(key);
    watch_event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    rearm();
    const auto callback = [](PVOID context, BOOLEAN) {
        auto* self = static_cast<RegistryStore*>(context);
        self->loop_->post([self] {
            self->rearm();
            self->on_change_();
        });
    };
    if (!win_api().RegisterWaitForSingleObject(&watch_wait_, watch_event_, callback, this, INFINITE,
                                               WT_EXECUTEDEFAULT)) {
        watch_wait_ = nullptr;
        return make_error("err_system", {"RegisterWaitForSingleObject", win_error_text(GetLastError())});
    }
    return ok_status();
}

} // namespace wolng
