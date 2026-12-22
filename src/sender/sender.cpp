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

#include "sender/sender.hpp"

#include "core/base32.hpp"
#include "core/ini.hpp"
#include "core/keys.hpp"
#include "core/packet.hpp"
#include "core/text.hpp"
#include "version.hpp"

#include <map>

namespace wolng {

namespace {

struct UsageError {};

struct SenderTarget {
    Mac mac{};
    std::string address; // host text, may be empty
    std::optional<std::uint16_t> port;
    std::optional<std::uint32_t> keyid;
};

struct SenderStore {
    std::optional<std::uint32_t> keyid;
    KeyMap keys;
    std::map<std::string, SenderTarget> targets;
};

const char* const reserved_names[] = {"key", "target", "version", "help"};

bool is_reserved(const std::string& name)
{
    for (const char* r : reserved_names) {
        if (name == r) {
            return true;
        }
    }
    return false;
}

std::vector<Error> parse_store(const std::string& text, const std::string& path, SenderStore& store)
{
    auto parsed = parse_ini(text, path);
    auto errors = parsed.errors;
    IniDocument keys;
    for (auto& section : parsed.document.sections) {
        if (section.name == "key") {
            keys.sections.push_back(section);
            continue;
        }
        const bool general = section.name == "general" && section.arg.empty();
        const bool target = section.name == "target" && !section.arg.empty() && !is_reserved(section.arg);
        if (!general && !target) {
            errors.push_back(make_error("err_store_bad_section", {section.location}));
            continue;
        }
        SenderTarget t;
        bool has_mac = false;
        for (const auto& e : section.entries) {
            bool ok = true;
            if (e.key == "keyid") {
                const auto id = parse_keyid(e.value);
                ok = id.has_value();
                (general ? store.keyid : t.keyid) = id;
            } else if (target && e.key == "mac") {
                const auto mac = parse_mac(e.value);
                ok = mac.has_value();
                has_mac = ok;
                t.mac = mac.value_or(Mac{});
            } else if (target && e.key == "address") {
                const auto a = parse_address(e.value);
                ok = a.has_value() && !a->port;
                t.address = e.value;
            } else if (target && e.key == "port") {
                t.port = parse_port(e.value);
                ok = t.port.has_value();
            } else {
                errors.push_back(make_error("err_store_unknown_key", {e.location, e.key}));
                continue;
            }
            if (!ok) {
                errors.push_back(make_error("err_store_bad_value", {e.location, e.key}));
            }
        }
        if (target) {
            if (!has_mac) {
                errors.push_back(make_error("err_store_bad_value", {section.location, "mac"}));
            }
            store.targets[section.arg] = t;
        }
    }
    auto k = load_keys(keys);
    wipe(keys);
    wipe(parsed.document);
    errors.insert(errors.end(), k.errors.begin(), k.errors.end());
    store.keys = std::move(k.keys);
    return errors;
}

std::string format_store(const SenderStore& store)
{
    IniDocument doc;
    if (store.keyid) {
        doc.add_section("general").entries.push_back({"keyid", std::to_string(*store.keyid), {}});
    }
    auto keys = keys_document(store.keys);
    for (auto& s : keys.sections) {
        doc.sections.push_back(s);
    }
    wipe(keys);
    for (const auto& [name, t] : store.targets) {
        auto& s = doc.add_section("target", name);
        s.entries.push_back({"mac", format_mac(t.mac), {}});
        if (!t.address.empty()) {
            s.entries.push_back({"address", t.address, {}});
        }
        if (t.port) {
            s.entries.push_back({"port", std::to_string(*t.port), {}});
        }
        if (t.keyid) {
            s.entries.push_back({"keyid", std::to_string(*t.keyid), {}});
        }
    }
    auto text = write_ini(doc);
    wipe(doc);
    return text;
}

class Sender {
public:
    explicit Sender(SenderEnv& env) : env_(env) {}

    int main(const std::vector<std::string>& args)
    {
        try {
            args_ = args;
            return dispatch();
        } catch (const UsageError&) {
            print_error(make_error("err_usage", {"wolng"}));
            return 2;
        }
    }

private:
    void print_error(const Error& e) const { *env_.err << render(env_.translator, e) << '\n'; }

    int fail(const Error& e) const
    {
        print_error(e);
        return 1;
    }

    std::optional<std::string> take_option(const std::string& name)
    {
        for (std::size_t i = 0; i < args_.size(); ++i) {
            if (args_[i] != name) {
                continue;
            }
            if (i + 1 >= args_.size()) {
                throw UsageError{};
            }
            std::string value = args_[i + 1];
            args_.erase(args_.begin() + static_cast<std::ptrdiff_t>(i),
                        args_.begin() + static_cast<std::ptrdiff_t>(i) + 2);
            return value;
        }
        return std::nullopt;
    }

    bool take_flag(const std::string& name)
    {
        for (std::size_t i = 0; i < args_.size(); ++i) {
            if (args_[i] == name) {
                args_.erase(args_.begin() + static_cast<std::ptrdiff_t>(i));
                return true;
            }
        }
        return false;
    }

    void expect_count(std::size_t n) const
    {
        if (args_.size() != n) {
            throw UsageError{};
        }
        for (const auto& a : args_) {
            if (a.size() > 1 && a[0] == '-') {
                throw UsageError{};
            }
        }
    }

    std::uint32_t keyid_of(const std::string& text) const
    {
        const auto id = parse_keyid(text);
        if (!id) {
            throw UsageError{};
        }
        return *id;
    }

    bool load()
    {
        auto text = env_.read_file(path_);
        if (!text) {
            print_error(text.error());
            return false;
        }
        const auto errors = parse_store(*text, path_, store_);
        secure_zero(text->data(), text->size());
        for (const auto& e : errors) {
            print_error(e);
        }
        return errors.empty();
    }

    int save()
    {
        auto text = format_store(store_);
        auto st = env_.write_file(path_, text);
        secure_zero(text.data(), text.size());
        return st ? 0 : fail(st.error());
    }

    int dispatch()
    {
        path_ = take_option("-config").value_or(env_.default_config);
        if (args_.empty()) {
            throw UsageError{};
        }
        const std::string cmd = args_[0];
        if (cmd == "help" || cmd == "-h" || cmd == "--help") {
            if (args_.size() != 1) {
                throw UsageError{};
            }
            *env_.out << render(env_.translator, "help_sender") << '\n';
            return 0;
        }
        if (cmd == "version") {
            expect_count(1);
            *env_.out << "wolng " << version_string << '\n';
            return 0;
        }
        if (cmd == "key") {
            return key();
        }
        if (cmd == "target") {
            return target();
        }
        return send();
    }

    int key()
    {
        const auto comment = take_option("-comment");
        const bool force = take_flag("-force");
        if (args_.size() < 2) {
            throw UsageError{};
        }
        const std::string sub = args_[1];
        if (!load()) {
            return 1;
        }
        if (sub == "list") {
            expect_count(2);
            for (const auto& [id, entry] : store_.keys) {
                *env_.out << id << '\t' << entry.comment << '\n';
            }
            return 0;
        }
        if (args_.size() < 3) {
            throw UsageError{};
        }
        const auto id = keyid_of(args_[2]);
        const auto existing = store_.keys.find(id);
        if (sub == "generate" || sub == "set") {
            KeyEntry entry;
            if (sub == "generate") {
                expect_count(3);
                if (existing != store_.keys.end() && !force) {
                    return fail(make_error("err_key_exists", {std::to_string(id)}));
                }
                std::vector<std::uint8_t> bytes(key_generated_bytes);
                env_.random(bytes);
                entry.secret = Secret(std::move(bytes));
            } else {
                expect_count(4);
                std::string text = args_[3] == "-" ? env_.read_stdin() : args_[3];
                auto secret = parse_secret(trim(text));
                secure_zero(text.data(), text.size());
                if (!secret) {
                    return fail(secret.error());
                }
                entry.secret = std::move(*secret);
            }
            entry.comment = comment ? *comment : (existing != store_.keys.end() ? existing->second.comment : "");
            auto b32 = base32_encode(entry.secret.bytes());
            store_.keys[id] = std::move(entry);
            const int rc = save();
            if (rc == 0 && sub == "generate") {
                *env_.out << b32 << '\n' << otpauth_uri(env_.host_name(), id, b32) << '\n';
            }
            secure_zero(b32.data(), b32.size());
            return rc;
        }
        expect_count(3);
        if (existing == store_.keys.end()) {
            return fail(make_error("err_key_missing", {std::to_string(id)}));
        }
        if (sub == "show") {
            auto b32 = base32_encode(existing->second.secret.bytes());
            *env_.out << b32 << '\n';
            secure_zero(b32.data(), b32.size());
            return 0;
        }
        if (sub != "delete") {
            throw UsageError{};
        }
        store_.keys.erase(existing);
        return save();
    }

    int target()
    {
        const auto keyid = take_option("-keyid");
        if (args_.size() < 2) {
            throw UsageError{};
        }
        const std::string sub = args_[1];
        if (!load()) {
            return 1;
        }
        if (sub == "list") {
            expect_count(2);
            for (const auto& [name, t] : store_.targets) {
                *env_.out << name << '\t' << format_mac(t.mac) << '\t' << (t.address.empty() ? "-" : t.address) << '\t'
                          << (t.port ? std::to_string(*t.port) : "-") << '\t'
                          << (t.keyid ? std::to_string(*t.keyid) : "-") << '\n';
            }
            return 0;
        }
        if (sub == "remove") {
            expect_count(3);
            if (store_.targets.erase(args_[2]) == 0) {
                return fail(make_error("err_target_not_stored", {args_[2]}));
            }
            return save();
        }
        if (sub != "add" || args_.size() < 4 || args_.size() > 5) {
            throw UsageError{};
        }
        expect_count(args_.size());
        const std::string name = args_[2];
        const auto mac = parse_mac(args_[3]);
        if (is_reserved(name) || parse_mac(name) || !mac || !is_usable_mac(*mac)) {
            throw UsageError{};
        }
        SenderTarget t;
        t.mac = *mac;
        if (args_.size() == 5) {
            const auto a = parse_address(args_[4]);
            if (!a) {
                throw UsageError{};
            }
            t.address = a->ip && a->ip->family == Family::v6 ? format_ip(*a->ip) : a->host;
            t.port = a->port;
        }
        if (keyid) {
            t.keyid = keyid_of(*keyid);
        }
        store_.targets[name] = t;
        return save();
    }

    int send()
    {
        const auto action_text = take_option("-action");
        const auto keyid_text = take_option("-keyid");
        const auto key_text = take_option("-key");
        const auto code_text = take_option("-code");
        const auto port_text = take_option("-port");
        if (args_.empty() || args_.size() > 2) {
            throw UsageError{};
        }
        expect_count(args_.size());
        const auto action = parse_action(action_text.value_or("start"));
        std::optional<std::uint16_t> port_option;
        if (port_text) {
            port_option = parse_port(*port_text);
        }
        std::optional<std::uint32_t> code;
        if (code_text) {
            const auto v = parse_uint(*code_text, code_modulus - 1);
            if (code_text->size() == 6 && v) {
                code = static_cast<std::uint32_t>(*v);
            }
        }
        std::optional<HostPort> address;
        if (args_.size() == 2) {
            address = parse_address(args_[1]);
        }
        if (!action || (port_text && !port_option) || (code_text && !code) || (args_.size() == 2 && !address)) {
            throw UsageError{};
        }
        std::optional<std::uint32_t> keyid;
        if (keyid_text) {
            keyid = keyid_of(*keyid_text);
        }
        if (code && (*action != Action::start || key_text)) {
            throw UsageError{};
        }
        if (!load()) {
            return 1;
        }

        Mac mac{};
        const SenderTarget* target = nullptr;
        if (const auto m = parse_mac(args_[0])) {
            mac = *m;
        } else {
            const auto it = store_.targets.find(args_[0]);
            if (it == store_.targets.end()) {
                return fail(make_error("err_bad_target", {args_[0]}));
            }
            target = &it->second;
            mac = target->mac;
        }
        if (!keyid && target != nullptr) {
            keyid = target->keyid;
        }
        if (!keyid) {
            keyid = store_.keyid;
        }

        Secret secret;
        if (key_text) {
            if (!keyid) {
                throw UsageError{};
            }
            std::string text = *key_text == "-" ? env_.read_stdin() : *key_text;
            if (*key_text != "-") {
                print_error(make_error("warn_key_visible"));
            }
            auto s = parse_secret(trim(text));
            secure_zero(text.data(), text.size());
            if (!s) {
                return fail(s.error());
            }
            secret = std::move(*s);
        } else if (keyid && !code) {
            const auto it = store_.keys.find(*keyid);
            if (it == store_.keys.end()) {
                return fail(make_error("err_key_missing", {std::to_string(*keyid)}));
            }
            secret = it->second.secret;
        }
        if (*action != Action::start && secret.empty()) {
            return fail(make_error("err_action_needs_key", {std::string(action_name(*action))}));
        }
        if (code && !keyid) {
            throw UsageError{};
        }

        Packet packet{mac, std::nullopt};
        if (code) {
            packet.password = Password{*keyid, *code};
        } else if (!secret.empty()) {
            auto step = time_step(env_.clock->unix_time());
            while (code_collides(*env_.hmac, secret.bytes(), step, *action)) {
                print_error(make_error("msg_wait_ambiguous"));
                env_.sleep_until(static_cast<std::int64_t>(step + 1) * time_step_seconds);
                step = time_step(env_.clock->unix_time());
            }
            packet.password = Password{*keyid, action_code(*env_.hmac, secret.bytes(), step, *action)};
        }

        std::string host = "255.255.255.255";
        std::optional<std::uint16_t> port;
        if (address) {
            host = address->host;
            port = address->port;
        } else if (target != nullptr && !target->address.empty()) {
            host = target->address;
        }
        if (port_option) {
            port = port_option;
        } else if (!port && target != nullptr) {
            port = target->port;
        }
        const auto literal = parse_ip(host);
        auto ip = literal ? Expected<IpAddress>(*literal) : env_.resolve(host);
        if (!ip) {
            return fail(ip.error());
        }
        const auto payload = build_packet(packet);
        auto st = env_.send(*ip, port.value_or(9), payload);
        return st ? 0 : fail(st.error());
    }

    SenderEnv& env_;
    std::vector<std::string> args_;
    std::string path_;
    SenderStore store_;
};

} // namespace

bool code_collides(const HmacSha1& hmac, std::span<const std::uint8_t> key, std::uint64_t step, Action action)
{
    const auto code = action_code(hmac, key, step, action);
    for (int a = 0; a < action_count; ++a) {
        if (static_cast<Action>(a) == action) {
            continue;
        }
        for (std::uint64_t s = step - 1; s != step + 2; ++s) {
            if (action_code(hmac, key, s, static_cast<Action>(a)) == code) {
                return true;
            }
        }
    }
    return false;
}

int sender_cli(const std::vector<std::string>& args, SenderEnv& env)
{
    return Sender(env).main(args);
}

} // namespace wolng
