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

#include "core/config.hpp"

#include "core/keys.hpp"
#include "core/text.hpp"

#include <algorithm>
#include <functional>
#include <map>
#include <set>

namespace wolng {

namespace {

constexpr std::uint64_t max_delay = 86400;

KeyInfo uint_key(std::string_view name, std::uint64_t min, std::uint64_t max, std::string_view module = {})
{
    return {name, KeyType::uinteger, false, min, max, module};
}

KeyInfo key(std::string_view name, KeyType type, bool list = false, std::string_view module = {})
{
    return {name, type, list, 0, 0, module};
}

std::vector<SectionInfo> build_schema()
{
    std::vector<SectionInfo> s;
    s.push_back({"general",
                 "General",
                 ArgKind::none,
                 {key("listen", KeyType::listen, true), key("rebind", KeyType::boolean), uint_key("totp_window", 0, 10),
                  uint_key("max_failures_per_minute", 1, 10000), uint_key("max_failures_total_per_minute", 1, 100000),
                  key("log_level", KeyType::level)},
                 {}});
    s.push_back({"priority", "Priority", ArgKind::none, {uint_key("", 0, 1000)}, {}, true});
    s.push_back({"host",
                 "Host",
                 ArgKind::none,
                 {key("enabled", KeyType::boolean), key("mac", KeyType::mac, true),
                  uint_key("shutdown_delay", 0, max_delay), uint_key("restart_delay", 0, max_delay)},
                 {"host"}});
    s.push_back({"relay",
                 "Relay",
                 ArgKind::none,
                 {key("forward", KeyType::forward, true), key("forward_unknown", KeyType::boolean),
                  key("strip_password", KeyType::boolean), key("protect_mode", KeyType::protect_mode),
                  key("protect", KeyType::mac, true), uint_key("forward_rate", 1, 100000),
                  uint_key("forward_burst", 1, 100000), uint_key("dedup_window", 0, 3600)},
                 {"relay"}});
    s.push_back(
        {"mac",
         "Mac",
         ArgKind::mac,
         {uint_key("shutdown_delay", 0, max_delay), uint_key("restart_delay", 0, max_delay),
          key("forward", KeyType::forward, true, "relay"), key("strip_password", KeyType::boolean, false, "relay")},
         {}});
    s.push_back({"machines",
                 "Machines",
                 ArgKind::none,
                 {uint_key("cache_ttl", 1, 1440), uint_key("shutdown_delay", 0, max_delay),
                  uint_key("restart_delay", 0, max_delay)},
                 {}});
    SectionInfo profile{"profile",
                        "Profile",
                        ArgKind::name,
                        {key("list", KeyType::command), key("status", KeyType::command), key("start", KeyType::command),
                         key("shutdown", KeyType::command), key("shutdown_now", KeyType::command),
                         key("stop", KeyType::command), key("reset", KeyType::command),
                         key("restart", KeyType::command), key("running_states", KeyType::text, true),
                         uint_key("timeout", 1, max_delay)},
                        {"command"}};
#if !defined(_WIN32)
    profile.keys.push_back(key("run_as", KeyType::text));
#endif
    s.push_back(profile);
    s.push_back({"hyperv",
                 "HyperV",
                 ArgKind::none,
                 {key("enabled", KeyType::boolean), uint_key("timeout", 1, max_delay)},
                 {"hyperv"}});
    s.push_back({"libvirt",
                 "Libvirt",
                 ArgKind::none,
                 {key("enabled", KeyType::boolean), key("uri", KeyType::text), uint_key("timeout", 1, max_delay)},
                 {"libvirt"}});
    s.push_back({"docker",
                 "Docker",
                 ArgKind::none,
                 {key("enabled", KeyType::boolean, false, "docker-container"), key("socket", KeyType::text),
                  uint_key("timeout", 1, max_delay), uint_key("update_timeout", 1, max_delay)},
                 {"docker-container", "docker-compose"}});
    s.push_back(
        {"compose",
         "Compose",
         ArgKind::none,
         {key("enabled", KeyType::boolean), key("stacks", KeyType::text, true), key("command", KeyType::command)},
         {"docker-compose"}});
    s.push_back({"portainer",
                 "Portainer",
                 ArgKind::none,
                 {key("enabled", KeyType::boolean), key("url", KeyType::text), key("api_key", KeyType::text),
                  key("verify_tls", KeyType::boolean), uint_key("timeout", 1, max_delay),
                  uint_key("update_timeout", 1, max_delay)},
                 {"docker-portainer"}});
    s.push_back({"multiplex",
                 "Multiplex",
                 ArgKind::name,
                 {key("mac", KeyType::mac), key("targets", KeyType::text, true)},
                 {"multiplex"}});
    return s;
}

std::string yes_no(bool v)
{
    return v ? "yes" : "no";
}

std::string_view protect_mode_name(ProtectMode m)
{
    static constexpr std::string_view names[] = {"off", "include", "exclude"};
    return names[static_cast<std::size_t>(m)];
}

std::optional<ProtectMode> parse_protect_mode(std::string_view v)
{
    if (v == "off") {
        return ProtectMode::off;
    }
    if (v == "include") {
        return ProtectMode::include;
    }
    if (v == "exclude") {
        return ProtectMode::exclude;
    }
    return std::nullopt;
}

// A parsed value of any key type.
struct Value {
    std::uint64_t number = 0;
    bool flag = false;
    Level level = Level::info;
    ProtectMode mode = ProtectMode::off;
    std::vector<ListenEntry> listen;
    std::vector<Mac> macs;
    std::vector<ForwardEntry> forward;
    std::vector<std::string> texts;
};

class Loader {
public:
    Loader(const IniDocument& doc, const ModuleNames& loaded) : doc_(doc), loaded_(loaded) {}

    ConfigLoad run()
    {
        result_.config = default_config();
        std::set<std::string> mac_sections;
        for (const auto& section : doc_.sections) {
            const auto* info = find_section(section.name);
            if (info == nullptr) {
                error("err_cfg_unknown_section", section.location, {section.name});
                continue;
            }
            if (!is_loaded(*info, loaded_)) {
                result_.unused.push_back(section.arg.empty() ? section.name : section.name + " " + section.arg);
                continue;
            }
            std::string arg;
            if (info->arg == ArgKind::none) {
                if (!section.arg.empty()) {
                    error("err_cfg_unexpected_arg", section.location, {section.name});
                    continue;
                }
            } else {
                const auto canon = canonical_arg(info->arg, section.arg);
                if (!canon) {
                    error("err_cfg_bad_arg", section.location, {section.name, section.arg});
                    continue;
                }
                arg = *canon;
                if (!mac_sections.insert(section.name + " " + arg).second) {
                    error("err_cfg_duplicate_section", section.location, {section.name + " " + arg});
                    continue;
                }
            }
            load_section(*info, section, arg);
        }
        check_rules();
        return std::move(result_);
    }

private:
    void error(std::string id, const std::string& location, std::vector<std::string> args)
    {
        args.insert(args.begin(), location);
        result_.errors.push_back(make_error(std::move(id), std::move(args)));
    }

    std::optional<Value> parse_value(const KeyInfo& k, const IniEntry& e, Value& acc)
    {
        const auto& v = e.value;
        bool ok = false;
        if (k.type == KeyType::uinteger) {
            const auto n = parse_uint(v, k.max);
            if (!n || *n < k.min) {
                error("err_cfg_out_of_range", e.location, {e.key, v, std::to_string(k.min), std::to_string(k.max)});
                return std::nullopt;
            }
            acc.number = *n;
            return acc;
        }
        if (k.type == KeyType::boolean) {
            const auto b = parse_bool(v);
            ok = b.has_value();
            acc.flag = b.value_or(false);
        } else if (k.type == KeyType::level) {
            const auto l = parse_level(v);
            ok = l.has_value();
            acc.level = l.value_or(Level::info);
        } else if (k.type == KeyType::protect_mode) {
            const auto m = parse_protect_mode(v);
            ok = m.has_value();
            acc.mode = m.value_or(ProtectMode::off);
        } else if (k.type == KeyType::listen) {
            const auto l = parse_listen(v);
            ok = l.has_value();
            if (ok) {
                acc.listen.push_back(*l);
            }
        } else if (k.type == KeyType::mac) {
            const auto m = parse_mac(v);
            ok = m.has_value();
            if (ok) {
                acc.macs.push_back(*m);
            }
        } else if (k.type == KeyType::forward) {
            const auto f = parse_forward(v);
            ok = f.has_value();
            if (ok) {
                acc.forward.push_back(*f);
            }
        } else {
            ok = !v.empty() && (k.type != KeyType::command || parse_command(v).ok());
            if (ok) {
                acc.texts.push_back(v);
            }
        }
        if (!ok) {
            error("err_cfg_bad_value", e.location, {e.key, v});
            return std::nullopt;
        }
        return acc;
    }

    void load_section(const SectionInfo& info, const IniSection& section, const std::string& arg)
    {
        std::map<std::string, Value> values;
        for (const auto& e : section.entries) {
            const auto* k = find_key(info, e.key);
            if (k == nullptr) {
                error("err_cfg_unknown_key", e.location, {section.name, e.key});
                continue;
            }
            if (!is_loaded(info, *k, loaded_)) {
                result_.unused.push_back(section.name + (arg.empty() ? "" : " " + arg) + " " + e.key);
                continue;
            }
            if (info.any_key) {
                priority_names_.emplace_back(e.key, e.location);
            }
            const std::string id = section.name + "/" + e.key;
            if (!k->list && !seen_single_.insert(id + "/" + arg).second) {
                error("err_cfg_duplicate_key", e.location, {e.key});
                continue;
            }
            auto& acc = values[e.key];
            parse_value(*k, e, acc);
        }
        apply(section.name, arg, values);
    }

    void apply(const std::string& section, const std::string& arg, std::map<std::string, Value>& v)
    {
        auto& c = result_.config;
        auto has = [&](const char* k) { return v.count(k) != 0; };
        if (section == "priority") {
            for (auto& [name, value] : v) {
                c.priority[name] = static_cast<std::uint32_t>(value.number);
            }
            return;
        }
        if (section == "general") {
            if (has("listen")) {
                c.listen = v["listen"].listen;
            }
            if (has("rebind")) {
                c.rebind = v["rebind"].flag;
            }
            if (has("totp_window")) {
                c.totp_window = static_cast<std::uint32_t>(v["totp_window"].number);
            }
            if (has("max_failures_per_minute")) {
                c.max_failures_per_minute = static_cast<std::uint32_t>(v["max_failures_per_minute"].number);
            }
            if (has("max_failures_total_per_minute")) {
                c.max_failures_total_per_minute = static_cast<std::uint32_t>(v["max_failures_total_per_minute"].number);
            }
            if (has("log_level")) {
                c.log_level = v["log_level"].level;
            }
        } else if (section == "host") {
            if (has("enabled")) {
                c.host_enabled = v["enabled"].flag;
            }
            if (has("mac")) {
                c.host_macs = v["mac"].macs;
            }
            if (has("shutdown_delay")) {
                c.host_shutdown_delay = static_cast<std::uint32_t>(v["shutdown_delay"].number);
            }
            if (has("restart_delay")) {
                c.host_restart_delay = static_cast<std::uint32_t>(v["restart_delay"].number);
            }
        } else if (section == "relay") {
            if (has("forward")) {
                c.forward = v["forward"].forward;
            }
            if (has("forward_unknown")) {
                c.forward_unknown = v["forward_unknown"].flag;
            }
            if (has("strip_password")) {
                c.strip_password = v["strip_password"].flag;
            }
            if (has("protect_mode")) {
                c.protect_mode = v["protect_mode"].mode;
            }
            if (has("protect")) {
                c.protect = v["protect"].macs;
            }
            if (has("forward_rate")) {
                c.forward_rate = static_cast<std::uint32_t>(v["forward_rate"].number);
            }
            if (has("forward_burst")) {
                c.forward_burst = static_cast<std::uint32_t>(v["forward_burst"].number);
            }
            if (has("dedup_window")) {
                c.dedup_window = static_cast<std::uint32_t>(v["dedup_window"].number);
            }
        } else if (section == "machines") {
            if (has("cache_ttl")) {
                c.cache_ttl = static_cast<std::uint32_t>(v["cache_ttl"].number);
            }
            if (has("shutdown_delay")) {
                c.machine_shutdown_delay = static_cast<std::uint32_t>(v["shutdown_delay"].number);
            }
            if (has("restart_delay")) {
                c.machine_restart_delay = static_cast<std::uint32_t>(v["restart_delay"].number);
            }
        } else if (section == "portainer") {
            if (has("enabled")) {
                c.portainer_enabled = v["enabled"].flag;
            }
            if (has("url") && !v["url"].texts.empty()) {
                c.portainer_url = v["url"].texts.front();
            }
            if (has("api_key") && !v["api_key"].texts.empty()) {
                c.portainer_api_key = v["api_key"].texts.front();
            }
            if (has("verify_tls")) {
                c.portainer_verify_tls = v["verify_tls"].flag;
            }
            if (has("timeout")) {
                c.portainer_timeout = static_cast<std::uint32_t>(v["timeout"].number);
            }
            if (has("update_timeout")) {
                c.portainer_update_timeout = static_cast<std::uint32_t>(v["update_timeout"].number);
            }
        } else if (section == "compose") {
            if (has("enabled")) {
                c.compose_enabled = v["enabled"].flag;
            }
            if (has("stacks")) {
                c.compose_stacks = v["stacks"].texts;
            }
            if (has("command") && !v["command"].texts.empty()) {
                c.compose_command = v["command"].texts.front();
            }
        } else if (section == "hyperv" || section == "libvirt" || section == "docker") {
            const bool hyperv = section == "hyperv";
            const bool libvirt = section == "libvirt";
            auto& enabled = hyperv ? c.hyperv_enabled : libvirt ? c.libvirt_enabled : c.docker_enabled;
            auto& timeout = hyperv ? c.hyperv_timeout : libvirt ? c.libvirt_timeout : c.docker_timeout;
            if (has("enabled")) {
                enabled = v["enabled"].flag;
            }
            if (has("timeout")) {
                timeout = static_cast<std::uint32_t>(v["timeout"].number);
            }
            if (has("uri") && !v["uri"].texts.empty()) {
                c.libvirt_uri = v["uri"].texts.front();
            }
            if (has("socket") && !v["socket"].texts.empty()) {
                c.docker_socket = v["socket"].texts.front();
            }
            if (has("update_timeout")) {
                c.docker_update_timeout = static_cast<std::uint32_t>(v["update_timeout"].number);
            }
        } else if (section == "profile") {
            Profile p;
            p.name = arg;
            const auto text = [&](const char* k) {
                return has(k) && !v[k].texts.empty() ? v[k].texts.front() : std::string();
            };
            p.list = text("list");
            p.status = text("status");
            p.start = text("start");
            p.shutdown = text("shutdown");
            p.shutdown_now = text("shutdown_now");
            p.stop = text("stop");
            p.reset = text("reset");
            p.restart = text("restart");
            p.run_as = text("run_as");
            if (has("running_states")) {
                p.running_states = v["running_states"].texts;
            }
            if (has("timeout")) {
                p.timeout = static_cast<std::uint32_t>(v["timeout"].number);
            }
            c.profiles.push_back(p);
        } else if (section == "multiplex") {
            MultiplexGroup g;
            g.name = arg;
            if (has("mac") && !v["mac"].macs.empty()) {
                g.mac = v["mac"].macs.front();
            }
            if (has("targets")) {
                g.targets = v["targets"].texts;
            }
            c.multiplex.push_back(g);
        } else {
            MacSettings m;
            m.mac = *parse_mac(arg);
            if (has("shutdown_delay")) {
                m.shutdown_delay = static_cast<std::uint32_t>(v["shutdown_delay"].number);
            }
            if (has("restart_delay")) {
                m.restart_delay = static_cast<std::uint32_t>(v["restart_delay"].number);
            }
            if (has("forward")) {
                m.forward = v["forward"].forward;
            }
            if (has("strip_password")) {
                m.strip_password = v["strip_password"].flag;
            }
            c.macs.push_back(m);
        }
    }

    void check_rules()
    {
        auto& c = result_.config;
        std::set<Mac> host;
        for (const auto& m : c.host_macs) {
            if (!host.insert(m).second) {
                result_.errors.push_back(make_error("err_cfg_duplicate_host_mac", {format_mac(m)}));
            }
        }
        if (c.protect_mode == ProtectMode::include && c.protect.empty()) {
            result_.errors.push_back(make_error("err_cfg_protect_empty"));
        }
        if (!c.portainer_url.empty() && !starts_with(to_lower(c.portainer_url), "https://")) {
            result_.errors.push_back(make_error("err_cfg_portainer_url", {c.portainer_url}));
        }
        if (!valid_secret_name(c.portainer_api_key)) {
            result_.errors.push_back(make_error("err_secret_name", {c.portainer_api_key}));
        }
        for (const auto& p : c.profiles) {
            if (p.list.empty()) {
                result_.errors.push_back(make_error("err_cfg_profile_incomplete", {p.name}));
            }
        }
        check_groups();
        const auto& modules = release_modules();
        for (const auto& [name, location] : priority_names_) {
            const bool module = std::find(modules.begin(), modules.end(), name) != modules.end();
            const bool profile = std::any_of(c.profiles.begin(), c.profiles.end(),
                                             [&name = name](const Profile& p) { return p.name == name; });
            if (module && loaded_.count(name) == 0) {
                result_.unused.push_back("priority " + name);
                c.priority.erase(name);
            } else if (!module && !profile) {
                error("err_cfg_priority_unknown", location, {name});
            }
        }
    }

    // MUX-2
    void check_groups()
    {
        const auto& groups = result_.config.multiplex;
        std::set<Mac> macs;
        for (const auto& g : groups) {
            if (!g.mac || g.targets.empty()) {
                result_.errors.push_back(make_error("err_cfg_multiplex_incomplete", {g.name}));
            } else if (!macs.insert(*g.mac).second) {
                result_.errors.push_back(make_error("err_cfg_multiplex_mac", {format_mac(*g.mac)}));
            }
        }
        // Depth-first search; a group on the current path that is reached again closes a cycle.
        std::map<std::string, int> state; // 1: on the path, 2: done
        std::vector<std::string> path;
        std::function<bool(const MultiplexGroup&)> visit = [&](const MultiplexGroup& g) {
            state[g.name] = 1;
            path.push_back(g.name);
            for (const auto& t : g.targets) {
                const auto* sub = find_group(groups, t);
                if (sub == nullptr || state[sub->name] == 2) {
                    continue;
                }
                if (state[sub->name] == 1) {
                    path.push_back(sub->name);
                    return true;
                }
                if (visit(*sub)) {
                    return true;
                }
            }
            path.pop_back();
            state[g.name] = 2;
            return false;
        };
        for (const auto& g : groups) {
            if (state[g.name] == 0 && visit(g)) {
                const auto start = std::find(path.begin(), path.end(), path.back());
                result_.errors.push_back(
                    make_error("err_cfg_multiplex_cycle", {join(std::vector<std::string>(start, path.end()), " -> ")}));
                return;
            }
        }
    }

    const IniDocument& doc_;
    const ModuleNames& loaded_;
    ConfigLoad result_;
    std::vector<std::pair<std::string, std::string>> priority_names_; // name, location
    std::set<std::string> seen_single_;
};

void append_section(std::string& out, const std::string& header, const std::vector<std::string>& lines)
{
    if (!out.empty()) {
        out += '\n';
    }
    out += "[" + header + "]\n";
    for (const auto& l : lines) {
        out += l + "\n";
    }
}

// Sections of format_config as (header, body).
std::map<std::string, std::string> sections_of(const std::string& text)
{
    std::map<std::string, std::string> out;
    std::string current;
    for (const auto& line : split(text, '\n')) {
        if (!line.empty() && line.front() == '[') {
            current = line.substr(1, line.size() - 2);
            out[current];
        } else {
            out[current] += line + "\n";
        }
    }
    return out;
}

} // namespace

const std::vector<std::string_view>& release_modules()
{
    static const std::vector<std::string_view> names = {"host",           "command",          "relay",
                                                        "hyperv",         "libvirt",          "docker-container",
                                                        "docker-compose", "docker-portainer", "multiplex"};
    return names;
}

ModuleNames all_modules()
{
    const auto& names = release_modules();
    return ModuleNames(names.begin(), names.end());
}

std::uint32_t default_priority(std::string_view module)
{
    static constexpr std::pair<std::string_view, std::uint32_t> table[] = {
        {"host", 100},          {"multiplex", 90},        {"hyperv", 80},          {"libvirt", 80},
        {"docker-compose", 60}, {"docker-portainer", 55}, {"docker-container", 50}};
    for (const auto& [name, priority] : table) {
        if (name == module) {
            return priority;
        }
    }
    return module == "command" ? 40 : 0;
}

const std::vector<SectionInfo>& config_schema()
{
    static const std::vector<SectionInfo> schema = build_schema();
    return schema;
}

const SectionInfo* find_section(std::string_view name)
{
    for (const auto& s : config_schema()) {
        if (s.name == name) {
            return &s;
        }
    }
    return nullptr;
}

const KeyInfo* find_key(const SectionInfo& section, std::string_view key)
{
    if (section.any_key) {
        return key.empty() ? nullptr : &section.keys.front();
    }
    for (const auto& k : section.keys) {
        if (k.name == key) {
            return &k;
        }
    }
    return nullptr;
}

bool is_loaded(const SectionInfo& section, const ModuleNames& loaded)
{
    return section.modules.empty() || std::any_of(section.modules.begin(), section.modules.end(),
                                                  [&loaded](std::string_view m) { return loaded.count(m) != 0; });
}

bool is_loaded(const SectionInfo& section, const KeyInfo& key, const ModuleNames& loaded)
{
    return key.module.empty() ? is_loaded(section, loaded) : loaded.count(key.module) != 0;
}

std::optional<std::string> canonical_arg(ArgKind kind, std::string_view arg)
{
    if (kind == ArgKind::mac) {
        const auto mac = parse_mac(arg);
        if (!mac) {
            return std::nullopt;
        }
        return format_mac(*mac);
    }
    if (!valid_profile_name(arg)) {
        return std::nullopt;
    }
    return std::string(arg);
}

bool is_cross_key_rule(std::string_view error_id)
{
    return error_id == "err_cfg_protect_empty" || error_id == "err_cfg_profile_incomplete" ||
           error_id == "err_cfg_multiplex_incomplete" || error_id == "err_cfg_priority_unknown";
}

std::string default_docker_socket()
{
#if defined(_WIN32)
    return R"(\\.\pipe\docker_engine)";
#else
    return "/var/run/docker.sock";
#endif
}

const MacSettings* ServiceConfig::find_mac(const Mac& mac) const
{
    for (const auto& m : macs) {
        if (m.mac == mac) {
            return &m;
        }
    }
    return nullptr;
}

const MultiplexGroup* find_group(const std::vector<MultiplexGroup>& groups, std::string_view target)
{
    const auto mac = parse_mac(target);
    for (const auto& g : groups) {
        if (iequals(target, g.name) || iequals(target, g.id()) || (mac && g.mac == mac)) {
            return &g;
        }
    }
    return nullptr;
}

ServiceConfig default_config()
{
    ServiceConfig c;
    c.listen.push_back(*parse_listen("9"));
    return c;
}

ConfigLoad load_config(const IniDocument& document, const ModuleNames& loaded)
{
    return Loader(document, loaded).run();
}

std::uint32_t ServiceConfig::priority_of(std::string_view module) const
{
    const auto it = priority.find(std::string(module));
    return it != priority.end() ? it->second : default_priority(module);
}

std::uint32_t ServiceConfig::profile_priority(std::string_view profile) const
{
    const auto it = priority.find(std::string(profile));
    return it != priority.end() ? it->second : priority_of("command");
}

std::string format_config(const ServiceConfig& c, const ModuleNames& loaded)
{
    const auto has = [&loaded](std::string_view m) { return loaded.count(m) != 0; };
    std::string out;
    std::vector<std::string> lines;
    for (const auto& l : c.listen) {
        lines.push_back("listen = " + l.text);
    }
    lines.push_back("rebind = " + yes_no(c.rebind));
    lines.push_back("totp_window = " + std::to_string(c.totp_window));
    lines.push_back("max_failures_per_minute = " + std::to_string(c.max_failures_per_minute));
    lines.push_back("max_failures_total_per_minute = " + std::to_string(c.max_failures_total_per_minute));
    lines.push_back("log_level = " + std::string(level_name(c.log_level)));
    append_section(out, "general", lines);

    lines.clear();
    for (const auto& m : release_modules()) {
        if (has(m)) {
            lines.push_back(std::string(m) + " = " + std::to_string(c.priority_of(m)));
        }
    }
    if (has("command")) {
        for (const auto& p : c.profiles) {
            lines.push_back(p.name + " = " + std::to_string(c.profile_priority(p.name)));
        }
    }
    append_section(out, "priority", lines);

    if (has("host")) {
        lines.clear();
        lines.push_back("enabled = " + yes_no(c.host_enabled));
        for (const auto& m : c.host_macs) {
            lines.push_back("mac = " + format_mac(m));
        }
        lines.push_back("shutdown_delay = " + std::to_string(c.host_shutdown_delay));
        lines.push_back("restart_delay = " + std::to_string(c.host_restart_delay));
        append_section(out, "host", lines);
    }

    if (has("relay")) {
        lines.clear();
        for (const auto& f : c.forward) {
            lines.push_back("forward = " + f.text);
        }
        lines.push_back("forward_unknown = " + yes_no(c.forward_unknown));
        lines.push_back("strip_password = " + yes_no(c.strip_password));
        lines.push_back("protect_mode = " + std::string(protect_mode_name(c.protect_mode)));
        for (const auto& m : c.protect) {
            lines.push_back("protect = " + format_mac(m));
        }
        lines.push_back("forward_rate = " + std::to_string(c.forward_rate));
        lines.push_back("forward_burst = " + std::to_string(c.forward_burst));
        lines.push_back("dedup_window = " + std::to_string(c.dedup_window));
        append_section(out, "relay", lines);
    }

    lines.clear();
    lines.push_back("cache_ttl = " + std::to_string(c.cache_ttl));
    lines.push_back("shutdown_delay = " + std::to_string(c.machine_shutdown_delay));
    lines.push_back("restart_delay = " + std::to_string(c.machine_restart_delay));
    append_section(out, "machines", lines);
    if (has("hyperv")) {
        lines.clear();
        lines.push_back("enabled = " + yes_no(c.hyperv_enabled.value_or(true)));
        lines.push_back("timeout = " + std::to_string(c.hyperv_timeout));
        append_section(out, "hyperv", lines);
    }
    if (has("libvirt")) {
        lines.clear();
        lines.push_back("enabled = " + yes_no(c.libvirt_enabled.value_or(true)));
        lines.push_back("uri = " + c.libvirt_uri);
        lines.push_back("timeout = " + std::to_string(c.libvirt_timeout));
        append_section(out, "libvirt", lines);
    }
    if (has("docker-container") || has("docker-compose")) {
        lines.clear();
        if (has("docker-container")) {
            lines.push_back("enabled = " + yes_no(c.docker_enabled.value_or(true)));
        }
        lines.push_back("socket = " + c.docker_socket);
        lines.push_back("timeout = " + std::to_string(c.docker_timeout));
        lines.push_back("update_timeout = " + std::to_string(c.docker_update_timeout));
        append_section(out, "docker", lines);
    }
    if (has("docker-compose")) {
        lines.clear();
        lines.push_back("enabled = " + yes_no(c.compose_enabled.value_or(true)));
        for (const auto& s : c.compose_stacks) {
            lines.push_back("stacks = " + s);
        }
        lines.push_back("command = " + c.compose_command);
        append_section(out, "compose", lines);
    }
    if (has("docker-portainer")) {
        lines.clear();
        lines.push_back("enabled = " + yes_no(c.portainer_enabled.value_or(true)));
        if (!c.portainer_url.empty()) {
            lines.push_back("url = " + c.portainer_url);
        }
        lines.push_back("api_key = " + c.portainer_api_key);
        lines.push_back("verify_tls = " + yes_no(c.portainer_verify_tls));
        lines.push_back("timeout = " + std::to_string(c.portainer_timeout));
        lines.push_back("update_timeout = " + std::to_string(c.portainer_update_timeout));
        append_section(out, "portainer", lines);
    }
    if (has("command")) {
        for (const auto& p : c.profiles) {
            lines.clear();
            const std::pair<const char*, const std::string*> commands[] = {{"list", &p.list},
                                                                           {"status", &p.status},
                                                                           {"start", &p.start},
                                                                           {"shutdown", &p.shutdown},
                                                                           {"shutdown_now", &p.shutdown_now},
                                                                           {"stop", &p.stop},
                                                                           {"reset", &p.reset},
                                                                           {"restart", &p.restart}};
            for (const auto& [name, value] : commands) {
                if (!value->empty()) {
                    lines.push_back(std::string(name) + " = " + *value);
                }
            }
            for (const auto& s : p.running_states) {
                lines.push_back("running_states = " + s);
            }
            lines.push_back("timeout = " + std::to_string(p.timeout));
            if (!p.run_as.empty()) {
                lines.push_back("run_as = " + p.run_as);
            }
            append_section(out, "profile " + p.name, lines);
        }
    }
    if (has("multiplex")) {
        for (const auto& g : c.multiplex) {
            lines.clear();
            if (g.mac) {
                lines.push_back("mac = " + format_mac(*g.mac));
            }
            for (const auto& t : g.targets) {
                lines.push_back("targets = " + t);
            }
            append_section(out, "multiplex " + g.name, lines);
        }
    }

    for (const auto& m : c.macs) {
        lines.clear();
        if (m.shutdown_delay) {
            lines.push_back("shutdown_delay = " + std::to_string(*m.shutdown_delay));
        }
        if (m.restart_delay) {
            lines.push_back("restart_delay = " + std::to_string(*m.restart_delay));
        }
        if (has("relay")) {
            if (m.forward) {
                for (const auto& f : *m.forward) {
                    lines.push_back("forward = " + f.text);
                }
            }
            if (m.strip_password) {
                lines.push_back("strip_password = " + yes_no(*m.strip_password));
            }
        }
        append_section(out, "mac " + format_mac(m.mac), lines);
    }
    return out;
}

std::vector<std::string> changed_sections(const ServiceConfig& before, const ServiceConfig& after,
                                          const ModuleNames& loaded)
{
    const auto a = sections_of(format_config(before, loaded));
    const auto b = sections_of(format_config(after, loaded));
    std::set<std::string> names;
    for (const auto& [name, body] : a) {
        names.insert(name);
    }
    for (const auto& [name, body] : b) {
        names.insert(name);
    }
    std::vector<std::string> out;
    for (const auto& name : names) {
        const auto ia = a.find(name);
        const auto ib = b.find(name);
        if (ia == a.end() || ib == b.end() || ia->second != ib->second) {
            out.push_back(name);
        }
    }
    return out;
}

} // namespace wolng
