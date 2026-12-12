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

#include "core/expected.hpp"
#include "core/ini.hpp"
#include "core/secret.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace wolng {

inline constexpr std::size_t key_min_bytes = 10;
inline constexpr std::size_t key_max_bytes = 64;
inline constexpr std::size_t key_generated_bytes = 20;

struct KeyEntry {
    Secret secret;
    std::string comment;
};

using KeyMap = std::map<std::uint32_t, KeyEntry>;

// 1 .. 16777215
std::optional<std::uint32_t> parse_keyid(std::string_view text);

// KEY-1 input rules; error ids err_key_bad_base32 / err_key_bad_length.
Expected<Secret> parse_secret(std::string_view base32);

struct KeysLoad {
    KeyMap keys;
    std::vector<Error> errors;
};

// KEY-2 file format: [key <id>] secret = <Base32>, comment = <text>.
KeysLoad load_keys(const IniDocument& document);
IniDocument keys_document(const KeyMap& keys);

struct TargetGrant {
    std::vector<std::uint32_t> keyids;
    bool start_without_totp = false;

    bool allows(std::uint32_t keyid) const;
    bool operator==(const TargetGrant&) const = default;
};

using TargetMap = std::map<std::string, TargetGrant>;

struct TargetsLoad {
    TargetMap targets;
    std::vector<Error> errors;
};

// [target <id>] keyids = <id> (repeated), start_without_totp = yes|no.
TargetsLoad load_targets(const IniDocument& document);
IniDocument targets_document(const TargetMap& targets);

// Targets that name the key id (KEY-4).
std::vector<std::string> targets_using(const TargetMap& targets, std::uint32_t keyid);

// Secrets of the modules (KEY-6): name -> value bytes.
using SecretMap = std::map<std::string, Secret, std::less<>>;

struct SecretsLoad {
    SecretMap secrets;
    std::vector<Error> errors;
};

// Letters, digits, '-', '_', '.'.
bool valid_secret_name(std::string_view name);
// [secret <name>] value = <text>.
SecretsLoad load_secrets(const IniDocument& document);
IniDocument secrets_document(const SecretMap& secrets);

// otpauth URI of a generated key (KEY-3).
std::string otpauth_uri(const std::string& host, std::uint32_t keyid, const std::string& base32);

} // namespace wolng
