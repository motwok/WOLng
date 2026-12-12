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

#include "service/cli.hpp"

#include "core/base32.hpp"
#include "core/keys.hpp"
#include "core/text.hpp"
#include "version.hpp"

#include <algorithm>

namespace wolng {

namespace {

struct UsageError {};

struct StoreData {
    ServiceConfig config;
    TargetMap targets;
    KeyMap keys;
    SecretMap secrets;
    std::vector<std::string> unused;
    std::vector<Error> errors;
};

class Cli {
public:
    explicit Cli(ServiceCliEnv& env) : env_(env) {}

    int main(const std::vector<std::string>& args)
    {
        try {
            return dispatch(args);
        } catch (const UsageError&) {
            print_error(make_error("err_usage", {std::string(daemon_name)}));
            return 2;
        }
    }

private:
    int dispatch(const std::vector<std::string>& args)
    {
        args_ = args;
        if (args.empty()) {
            throw UsageError{};
        }
        const auto& cmd = args[0];
        if (cmd == "help" || cmd == "-h") {
            expect_count(1);
            *env_.out << render(env_.translator, "help_service", {std::string(daemon_name)}) << '\n';
            return 0;
        }
        if (cmd == "version") {
            expect_count(1);
            *env_.out << daemon_name << ' ' << version_string << '\n';
            return 0;
        }
        if (cmd != "run" && cmd != "service" && cmd != "config" && cmd != "key" && cmd != "secret" && cmd != "target" &&
            cmd != "module") {
            throw UsageError{};
        }
        if (!env_.is_admin()) {
            print_error(make_error("err_not_admin"));
            return 1;
        }
        if (cmd == "run") {
            return run();
        }
        if (cmd == "service") {
            expect_count(1);
            return env_.service();
        }
        if (cmd == "config") {
            return config();
        }
        if (cmd == "key") {
            return key();
        }
        if (cmd == "secret") {
            return secret();
        }
        if (cmd == "module") {
            return module();
        }
        return target();
    }

    // Names of the loaded modules (MOD-6).
    ModuleNames loaded() const
    {
        if (!loaded_) {
            loaded_.emplace();
            for (const auto& m : env_.modules()) {
                if (!m.skipped) {
                    loaded_->insert(m.name);
                }
            }
        }
        return *loaded_;
    }

    void expect_count(std::size_t n) const
    {
        if (args_.size() != n) {
            throw UsageError{};
        }
    }

    const std::string& arg(std::size_t i) const
    {
        if (i >= args_.size()) {
            throw UsageError{};
        }
        return args_[i];
    }

    // Removes "-name <value>" / "-name" options from args_ starting at index `from`.
    std::optional<std::string> take_option(const std::string& name, bool with_value, std::size_t from)
    {
        for (std::size_t i = from; i < args_.size(); ++i) {
            if (args_[i] != name) {
                continue;
            }
            std::string value;
            if (with_value) {
                if (i + 1 >= args_.size()) {
                    throw UsageError{};
                }
                value = args_[i + 1];
                args_.erase(args_.begin() + static_cast<std::ptrdiff_t>(i) + 1);
            }
            args_.erase(args_.begin() + static_cast<std::ptrdiff_t>(i));
            return value;
        }
        return std::nullopt;
    }

    void no_options_left(std::size_t from) const
    {
        for (std::size_t i = from; i < args_.size(); ++i) {
            if (args_[i].size() > 1 && args_[i][0] == '-') {
                throw UsageError{};
            }
        }
    }

    void print_error(const Error& e) const { *env_.err << render(env_.translator, e) << '\n'; }

    int fail(const Error& e) const
    {
        print_error(e);
        return 1;
    }

    int run()
    {
        RunOptions options;
        if (env_.config_option) {
            if (auto file = take_option("-config", true, 1)) {
                options.config_file = *file;
            }
        }
        if (auto level = take_option("-log-level", true, 1)) {
            options.level = parse_level(*level);
            if (!options.level) {
                throw UsageError{};
            }
        }
        expect_count(1);
        return env_.run(options);
    }

    StoreData load(ServiceStore& store) const
    {
        StoreData d;
        auto trust = store.check_trust();
        if (!trust) {
            d.errors.push_back(trust.error());
            return d;
        }
        auto config = store.read_config();
        auto targets = store.read_targets();
        auto keys = store.read_keys();
        auto secrets = store.read_secrets();
        for (auto* r : {&config, &targets, &keys, &secrets}) {
            if (!*r) {
                d.errors.push_back(r->error());
            } else {
                d.errors.insert(d.errors.end(), (*r)->errors.begin(), (*r)->errors.end());
            }
        }
        if (d.errors.empty()) {
            auto c = load_config(config->document, loaded());
            auto t = load_targets(targets->document);
            auto k = load_keys(keys->document);
            auto s = load_secrets(secrets->document);
            for (auto* list : {&c.errors, &t.errors, &k.errors, &s.errors}) {
                d.errors.insert(d.errors.end(), list->begin(), list->end());
            }
            d.config = std::move(c.config);
            d.unused = std::move(c.unused);
            d.targets = std::move(t.targets);
            d.keys = std::move(k.keys);
            d.secrets = std::move(s.secrets);
        }
        for (auto* r : {&keys, &secrets}) {
            if (*r) {
                wipe((*r)->document);
            }
        }
        return d;
    }

    // Loads and prints errors; nullopt if any.
    std::optional<StoreData> load_valid(ServiceStore& store) const
    {
        auto d = load(store);
        for (const auto& e : d.errors) {
            print_error(e);
        }
        if (!d.errors.empty()) {
            return std::nullopt;
        }
        return d;
    }

    int config()
    {
        const auto& sub = arg(1);
        auto store = env_.make_store({});
        if (sub == "check") {
            expect_count(2);
            const auto d = load_valid(*store);
            if (!d) {
                return 1;
            }
            for (const auto& name : d->unused) {
                *env_.out << render(env_.translator, "msg_section_unused", {name}) << '\n';
            }
            return 0;
        }
        if (sub == "show") {
            expect_count(2);
            const auto d = load_valid(*store);
            if (!d) {
                return 1;
            }
            *env_.out << format_config(d->config, loaded());
            return 0;
        }
        if (sub != "set") {
            throw UsageError{};
        }
        std::string section_name;
        std::string section_arg;
        std::string key_name;
        std::string value;
        if (args_.size() == 6) {
            section_name = args_[2];
            section_arg = args_[3];
            key_name = args_[4];
            value = args_[5];
        } else {
            expect_count(5);
            const auto parts = split(std::string(trim(args_[2])), ' ');
            section_name = parts[0];
            section_arg = parts.size() > 1 ? std::string(trim(args_[2].substr(parts[0].size()))) : "";
            key_name = args_[3];
            value = args_[4];
        }
        const auto* section = find_section(section_name);
        const KeyInfo* key = section == nullptr ? nullptr : find_key(*section, key_name);
        const auto canon = section == nullptr ? std::nullopt : canonical_arg(section->arg, section_arg);
        const bool arg_ok =
            section != nullptr && (section->arg == ArgKind::none ? section_arg.empty() : canon.has_value());
        if (key == nullptr || !arg_ok) {
            return fail(make_error("err_bad_setting",
                                   {section_name + (section_arg.empty() ? "" : " " + section_arg), key_name}));
        }
        std::vector<std::string> values;
        if (key->list) {
            for (const auto& v : split(value, ',')) {
                if (!trim(v).empty()) {
                    values.emplace_back(trim(v));
                }
            }
        } else {
            values.emplace_back(trim(value));
        }
        const std::string arg_text = section->arg == ArgKind::none ? std::string() : *canon;
        IniDocument check;
        auto& s = check.add_section(section_name, arg_text);
        for (const auto& v : values) {
            s.entries.push_back({key_name, v, "config set"});
        }
        // Only the value itself is checked here; rules across keys are checked
        // by config check and on load, so the keys can be set in any order.
        bool invalid = false;
        for (const auto& e : load_config(check, all_modules()).errors) {
            if (!is_cross_key_rule(e.id)) {
                print_error(e);
                invalid = true;
            }
        }
        if (invalid) {
            return 1;
        }
        auto st = store->set_config(*section, arg_text, *key, key_name, values);
        return st ? 0 : fail(st.error());
    }

    std::uint32_t keyid_arg(std::size_t i) const
    {
        const auto id = parse_keyid(arg(i));
        if (!id) {
            throw UsageError{};
        }
        return *id;
    }

    int key()
    {
        const auto& sub = arg(1);
        auto store = env_.make_store({});
        if (sub == "list") {
            expect_count(2);
            const auto d = load_valid(*store);
            if (!d) {
                return 1;
            }
            for (const auto& [id, entry] : d->keys) {
                *env_.out << id << '\t' << entry.comment << '\n';
            }
            return 0;
        }
        const auto comment = take_option("-comment", true, 2);
        const bool force = take_option("-force", false, 2).has_value();
        no_options_left(2);
        const auto id = keyid_arg(2);
        auto d = load_valid(*store);
        if (!d) {
            return 1;
        }
        const auto existing = d->keys.find(id);
        if (sub == "generate" || sub == "set") {
            KeyEntry entry;
            if (sub == "generate") {
                expect_count(3);
                if (existing != d->keys.end() && !force) {
                    return fail(make_error("err_key_exists", {std::to_string(id)}));
                }
                std::vector<std::uint8_t> bytes(key_generated_bytes);
                env_.random(bytes);
                entry.secret = Secret(std::move(bytes));
            } else {
                expect_count(4);
                std::string text = arg(3) == "-" ? env_.read_stdin() : arg(3);
                auto secret = parse_secret(trim(text));
                secure_zero(text.data(), text.size());
                if (!secret) {
                    return fail(secret.error());
                }
                entry.secret = std::move(*secret);
            }
            if (comment) {
                entry.comment = *comment;
            } else if (existing != d->keys.end()) {
                entry.comment = existing->second.comment;
            }
            auto b32 = base32_encode(entry.secret.bytes());
            d->keys[id] = std::move(entry);
            auto st = store->write_keys(d->keys);
            if (!st) {
                return fail(st.error());
            }
            if (sub == "generate") {
                *env_.out << b32 << '\n' << otpauth_uri(env_.host_name(), id, b32) << '\n';
            }
            secure_zero(b32.data(), b32.size());
            return 0;
        }
        expect_count(3);
        if (existing == d->keys.end()) {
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
        const auto users = targets_using(d->targets, id);
        if (!users.empty()) {
            if (!force) {
                return fail(make_error("err_key_in_use", {std::to_string(id), join(users, ", ")}));
            }
            for (const auto& t : users) {
                auto& ids = d->targets[t].keyids;
                ids.erase(std::remove(ids.begin(), ids.end(), id), ids.end());
            }
            auto st = store->write_targets(d->targets);
            if (!st) {
                return fail(st.error());
            }
        }
        d->keys.erase(existing);
        auto st = store->write_keys(d->keys);
        return st ? 0 : fail(st.error());
    }

    Expected<TargetInfo> resolve(const std::string& input) const
    {
        const auto mac = parse_mac(input);
        const auto colon = input.find(':');
        std::vector<TargetInfo> found;
        for (const auto& l : scanned()) {
            for (const auto& [t, state] : l.targets) {
                const auto own = t.id.find(':');
                const auto prefix = own == std::string::npos ? std::string() : t.id.substr(0, own);
                const auto rest = own == std::string::npos ? t.id : t.id.substr(own + 1);
                const bool prefixed = colon != std::string::npos && !prefix.empty() && input.substr(0, colon) == prefix;
                const auto wanted = prefixed ? input.substr(colon + 1) : input;
                const bool by_mac = !prefixed && mac && std::find(t.macs.begin(), t.macs.end(), *mac) != t.macs.end();
                if (t.name == wanted || iequals(rest, wanted) || iequals(t.id, wanted) || by_mac) {
                    found.push_back(TargetInfo{t.id, t.name, t.macs, true});
                }
            }
        }
        if (found.size() == 1) {
            return found.front();
        }
        if (found.size() > 1) {
            std::vector<std::string> ids;
            for (const auto& f : found) {
                ids.push_back(f.id);
            }
            return make_error("err_target_ambiguous", {input, join(ids, ", ")});
        }
        // A MAC of no machine: a relay target (RL-5).
        if (mac && loaded().count("relay") != 0) {
            const auto id = format_mac(*mac);
            return TargetInfo{id, id, {*mac}, true};
        }
        return make_error("err_bad_target", {input});
    }

    const std::vector<ModuleListing>& scanned() const
    {
        if (!scanned_) {
            scanned_ = env_.scan(config_, secrets_);
        }
        return *scanned_;
    }

    TargetInfo describe(const std::string& id) const
    {
        for (const auto& l : scanned()) {
            for (const auto& [t, state] : l.targets) {
                if (t.id == id) {
                    return TargetInfo{id, t.name, t.macs, true};
                }
            }
        }
        if (const auto mac = parse_mac(id)) {
            return TargetInfo{id, id, {*mac}, true};
        }
        return TargetInfo{id, "-", {}, false};
    }

    int target()
    {
        const auto& sub = arg(1);
        auto store = env_.make_store({});
        auto d = load_valid(*store);
        if (!d) {
            return 1;
        }
        config_ = d->config;
        secrets_ = d->secrets;
        if (sub == "scan") {
            expect_count(2);
            return scan();
        }
        if (sub == "list") {
            expect_count(2);
            for (const auto& [id, grant] : d->targets) {
                const auto info = describe(id);
                std::vector<std::string> macs;
                for (const auto& m : info.macs) {
                    macs.push_back(format_mac(m));
                }
                std::vector<std::string> ids;
                for (auto k : grant.keyids) {
                    ids.push_back(std::to_string(k));
                }
                *env_.out << id << '\t' << info.name << '\t' << (macs.empty() ? "-" : join(macs, ",")) << '\t'
                          << (ids.empty() ? "-" : join(ids, ",")) << '\t' << (grant.start_without_totp ? "yes" : "no")
                          << '\t' << (info.present ? "ok" : "missing") << '\n';
            }
            return 0;
        }
        if (sub == "remove") {
            expect_count(3);
            const auto it = d->targets.find(arg(2));
            std::string id = arg(2);
            if (it == d->targets.end()) {
                auto info = resolve(arg(2));
                id = info ? info->id : arg(2);
            }
            if (d->targets.erase(id) == 0) {
                return fail(make_error("err_target_not_stored", {arg(2)}));
            }
            auto st = store->write_targets(d->targets);
            return st ? 0 : fail(st.error());
        }
        const auto info = resolve(arg(2));
        if (!info) {
            return fail(info.error());
        }
        auto& grant = d->targets[info->id];
        if (sub == "start-without-totp") {
            expect_count(4);
            const auto flag = parse_bool(arg(3));
            if (!flag) {
                throw UsageError{};
            }
            grant.start_without_totp = *flag;
        } else if (sub == "grant" || sub == "revoke") {
            if (args_.size() < 4) {
                throw UsageError{};
            }
            for (std::size_t i = 3; i < args_.size(); ++i) {
                const auto id = keyid_arg(i);
                if (sub == "revoke") {
                    grant.keyids.erase(std::remove(grant.keyids.begin(), grant.keyids.end(), id), grant.keyids.end());
                } else if (d->keys.count(id) == 0) {
                    return fail(make_error("err_key_missing", {std::to_string(id)}));
                } else if (!grant.allows(id)) {
                    grant.keyids.push_back(id);
                }
            }
        } else {
            throw UsageError{};
        }
        auto st = store->write_targets(d->targets);
        return st ? 0 : fail(st.error());
    }

    int scan()
    {
        for (const auto& l : scanned()) {
            *env_.out << l.module << '\t' << (l.error ? "unavailable\t" + render(env_.translator, *l.error) : "ok")
                      << '\n';
        }
        for (const auto& l : scanned()) {
            for (const auto& [t, state] : l.targets) {
                std::vector<std::string> macs;
                for (const auto& mac : t.macs) {
                    macs.push_back(format_mac(mac));
                }
                *env_.out << t.id << '\t' << t.name << '\t' << (macs.empty() ? "-" : join(macs, ",")) << '\t' << state
                          << '\n';
            }
        }
        return 0;
    }

    int secret()
    {
        const auto& sub = arg(1);
        auto store = env_.make_store({});
        auto d = load_valid(*store);
        if (!d) {
            return 1;
        }
        if (sub == "list") {
            expect_count(2);
            for (const auto& [name, value] : d->secrets) {
                *env_.out << name << '\n';
            }
            return 0;
        }
        const auto& name = arg(2);
        if (!valid_secret_name(name)) {
            return fail(make_error("err_secret_name", {name}));
        }
        if (sub == "set") {
            expect_count(4);
            std::string text = arg(3) == "-" ? env_.read_stdin() : arg(3);
            const auto value = trim(text);
            d->secrets[name] = Secret(std::vector<std::uint8_t>(value.begin(), value.end()));
            secure_zero(text.data(), text.size());
        } else if (sub == "delete") {
            expect_count(3);
            if (d->secrets.erase(name) == 0) {
                return fail(make_error("err_secret_missing", {name}));
            }
        } else {
            throw UsageError{};
        }
        auto st = store->write_secrets(d->secrets);
        return st ? 0 : fail(st.error());
    }

    int module()
    {
        if (arg(1) != "list") {
            throw UsageError{};
        }
        expect_count(2);
        auto store = env_.make_store({});
        const auto d = load_valid(*store);
        if (!d) {
            return 1;
        }
        for (const auto& m : env_.modules()) {
            *env_.out << m.name << '\t' << m.version << '\t' << d->config.priority_of(m.name) << '\t'
                      << (m.skipped ? "skipped\t" + render(env_.translator, *m.skipped) : "loaded") << '\n';
        }
        return 0;
    }

    ServiceCliEnv& env_;
    std::vector<std::string> args_;
    ServiceConfig config_;
    SecretMap secrets_;
    mutable std::optional<ModuleNames> loaded_;
    mutable std::optional<std::vector<ModuleListing>> scanned_;
};

} // namespace

std::vector<ModuleListing> scan_modules(const std::vector<Module*>& modules, EventLoop& loop,
                                        const Translator* translator)
{
    std::vector<ModuleListing> out(modules.size());
    std::size_t outstanding = modules.size();
    const auto finish_one = [&outstanding, &loop] {
        if (--outstanding == 0) {
            loop.stop();
        }
    };
    for (std::size_t i = 0; i < modules.size(); ++i) {
        auto* module = modules[i];
        out[i].module = module->name();
        module->list([&, i, module](Expected<std::vector<Target>> result) {
            if (!result) {
                out[i].error = result.error();
                finish_one();
                return;
            }
            for (std::size_t j = 0; j < result->size(); ++j) {
                out[i].targets.push_back({(*result)[j], std::string()});
                ++outstanding;
                module->state((*result)[j], [&, i, j](Expected<std::string> state) {
                    out[i].targets[j].second = state ? *state : render(translator, state.error());
                    finish_one();
                });
            }
            finish_one();
        });
    }
    if (outstanding > 0) {
        loop.run();
    }
    return out;
}

int service_cli(const std::vector<std::string>& args, ServiceCliEnv& env)
{
    return Cli(env).main(args);
}

} // namespace wolng
