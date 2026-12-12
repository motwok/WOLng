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

#include "core/keys.hpp"

#include "core/base32.hpp"
#include "core/packet.hpp"
#include "core/text.hpp"

#include <algorithm>
#include <set>

namespace wolng {

std::optional<std::uint32_t> parse_keyid(std::string_view text)
{
    const auto v = parse_uint(text, max_keyid);
    if (!v || *v == 0) {
        return std::nullopt;
    }
    return static_cast<std::uint32_t>(*v);
}

Expected<Secret> parse_secret(std::string_view base32)
{
    auto bytes = base32_decode(base32);
    if (!bytes) {
        return make_error("err_key_bad_base32");
    }
    Secret secret(std::move(*bytes));
    if (secret.bytes().size() < key_min_bytes || secret.bytes().size() > key_max_bytes) {
        return make_error("err_key_bad_length", {std::to_string(key_min_bytes), std::to_string(key_max_bytes)});
    }
    return secret;
}

KeysLoad load_keys(const IniDocument& document)
{
    KeysLoad result;
    for (const auto& section : document.sections) {
        const auto keyid = parse_keyid(section.arg);
        if (section.name != "key" || !keyid) {
            result.errors.push_back(make_error("err_store_bad_section", {section.location}));
            continue;
        }
        if (result.keys.count(*keyid) != 0) {
            result.errors.push_back(make_error("err_store_duplicate_section", {section.location}));
            continue;
        }
        KeyEntry entry;
        bool has_secret = false;
        for (const auto& e : section.entries) {
            if (e.key == "secret") {
                auto secret = parse_secret(e.value);
                if (!secret) {
                    result.errors.push_back(make_error("err_store_bad_value", {e.location, e.key}));
                    continue;
                }
                entry.secret = std::move(*secret);
                has_secret = true;
            } else if (e.key == "comment") {
                entry.comment = e.value;
            } else {
                result.errors.push_back(make_error("err_store_unknown_key", {e.location, e.key}));
            }
        }
        if (!has_secret) {
            result.errors.push_back(make_error("err_store_missing_secret", {section.location}));
            continue;
        }
        result.keys.emplace(*keyid, std::move(entry));
    }
    return result;
}

IniDocument keys_document(const KeyMap& keys)
{
    IniDocument doc;
    for (const auto& [id, entry] : keys) {
        auto& s = doc.add_section("key", std::to_string(id));
        s.entries.push_back({"secret", base32_encode(entry.secret.bytes()), {}});
        if (!entry.comment.empty()) {
            s.entries.push_back({"comment", entry.comment, {}});
        }
    }
    return doc;
}

bool TargetGrant::allows(std::uint32_t keyid) const
{
    return std::find(keyids.begin(), keyids.end(), keyid) != keyids.end();
}

TargetsLoad load_targets(const IniDocument& document)
{
    TargetsLoad result;
    for (const auto& section : document.sections) {
        if (section.name != "target" || section.arg.empty()) {
            result.errors.push_back(make_error("err_store_bad_section", {section.location}));
            continue;
        }
        if (result.targets.count(section.arg) != 0) {
            result.errors.push_back(make_error("err_store_duplicate_section", {section.location}));
            continue;
        }
        TargetGrant grant;
        for (const auto& e : section.entries) {
            if (e.key == "keyids") {
                const auto id = parse_keyid(e.value);
                if (!id) {
                    result.errors.push_back(make_error("err_store_bad_value", {e.location, e.key}));
                    continue;
                }
                if (!grant.allows(*id)) {
                    grant.keyids.push_back(*id);
                }
            } else if (e.key == "start_without_totp") {
                const auto b = parse_bool(e.value);
                if (!b) {
                    result.errors.push_back(make_error("err_store_bad_value", {e.location, e.key}));
                    continue;
                }
                grant.start_without_totp = *b;
            } else {
                result.errors.push_back(make_error("err_store_unknown_key", {e.location, e.key}));
            }
        }
        result.targets.emplace(section.arg, std::move(grant));
    }
    return result;
}

IniDocument targets_document(const TargetMap& targets)
{
    IniDocument doc;
    for (const auto& [id, grant] : targets) {
        auto& s = doc.add_section("target", id);
        for (auto k : grant.keyids) {
            s.entries.push_back({"keyids", std::to_string(k), {}});
        }
        s.entries.push_back({"start_without_totp", grant.start_without_totp ? "yes" : "no", {}});
    }
    return doc;
}

std::vector<std::string> targets_using(const TargetMap& targets, std::uint32_t keyid)
{
    std::vector<std::string> out;
    for (const auto& [id, grant] : targets) {
        if (grant.allows(keyid)) {
            out.push_back(id);
        }
    }
    return out;
}

bool valid_secret_name(std::string_view name)
{
    return !name.empty() && std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
               c == '.';
    });
}

SecretsLoad load_secrets(const IniDocument& document)
{
    SecretsLoad result;
    for (const auto& section : document.sections) {
        if (section.name != "secret" || !valid_secret_name(section.arg)) {
            result.errors.push_back(make_error("err_store_bad_section", {section.location}));
            continue;
        }
        if (result.secrets.count(section.arg) != 0) {
            result.errors.push_back(make_error("err_store_duplicate_section", {section.location}));
            continue;
        }
        std::optional<Secret> value;
        for (const auto& e : section.entries) {
            if (e.key != "value") {
                result.errors.push_back(make_error("err_store_unknown_key", {e.location, e.key}));
                continue;
            }
            value = Secret(std::vector<std::uint8_t>(e.value.begin(), e.value.end()));
        }
        if (!value) {
            result.errors.push_back(make_error("err_store_missing_secret", {section.location}));
            continue;
        }
        result.secrets.emplace(section.arg, std::move(*value));
    }
    return result;
}

IniDocument secrets_document(const SecretMap& secrets)
{
    IniDocument doc;
    for (const auto& [name, value] : secrets) {
        const auto bytes = value.bytes();
        doc.add_section("secret", name).entries.push_back({"value", std::string(bytes.begin(), bytes.end()), {}});
    }
    return doc;
}

std::string otpauth_uri(const std::string& host, std::uint32_t keyid, const std::string& base32)
{
    std::string label;
    for (char c : host + "-" + std::to_string(keyid)) {
        const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
                           c == '.' || c == '_';
        if (plain) {
            label.push_back(c);
        } else {
            label += "%" + hex_byte(static_cast<std::uint8_t>(c));
        }
    }
    return "otpauth://totp/WOLng:" + label + "?secret=" + base32 + "&issuer=WOLng&algorithm=SHA1&digits=6&period=30";
}

} // namespace wolng
