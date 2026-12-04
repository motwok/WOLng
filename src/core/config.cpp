// SPDX-License-Identifier: AGPL-3.0-or-later
#include "core/config.hpp"

#include "core/text.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace wolng {

namespace {

constexpr std::uint64_t max_delay = 86400;

KeyInfo uint_key(std::string_view name, std::uint64_t min, std::uint64_t max)
{
    return {name, KeyType::uinteger, false, min, max};
}

KeyInfo key(std::string_view name, KeyType type, bool list = false)
{
    return {name, type, list, 0, 0};
}

std::vector<SectionInfo> build_schema(ProgramKind kind)
{
    std::vector<SectionInfo> s;
    s.push_back({"general",
                 "General",
                 ArgKind::none,
                 {key("listen", KeyType::listen, true), key("rebind", KeyType::boolean), uint_key("totp_window", 0, 10),
                  uint_key("max_failures_per_minute", 1, 10000), uint_key("max_failures_total_per_minute", 1, 100000),
                  key("log_level", KeyType::level)}});
    SectionInfo host{"host",
                     "Host",
                     ArgKind::none,
                     {key("mac", KeyType::mac, true), uint_key("shutdown_delay", 0, max_delay),
                      uint_key("restart_delay", 0, max_delay)}};
    if (kind != ProgramKind::hostd) {
        host.keys.insert(host.keys.begin(), key("enabled", KeyType::boolean));
    }
    s.push_back(host);
    SectionInfo mac{"mac",
                    "Mac",
                    ArgKind::mac,
                    {uint_key("shutdown_delay", 0, max_delay), uint_key("restart_delay", 0, max_delay)}};
    if (has_relay(kind)) {
        mac.keys.push_back(key("forward", KeyType::forward, true));
        mac.keys.push_back(key("strip_password", KeyType::boolean));
        s.push_back({"relay",
                     "Relay",
                     ArgKind::none,
                     {key("forward", KeyType::forward, true), key("forward_unknown", KeyType::boolean),
                      key("strip_password", KeyType::boolean), key("protect_mode", KeyType::protect_mode),
                      key("protect", KeyType::mac, true), uint_key("forward_rate", 1, 100000),
                      uint_key("forward_burst", 1, 100000), uint_key("dedup_window", 0, 3600)}});
    }
    s.push_back(mac);
    if (kind == ProgramKind::hyperv || kind == ProgramKind::vmd) {
        s.push_back({"machines",
                     "Machines",
                     ArgKind::none,
                     {uint_key("cache_ttl", 1, 1440), uint_key("shutdown_delay", 0, max_delay),
                      uint_key("restart_delay", 0, max_delay)}});
        SectionInfo profile{"profile",
                            "Profile",
                            ArgKind::name,
                            {key("list", KeyType::command), key("status", KeyType::command),
                             key("start", KeyType::command), key("shutdown", KeyType::command),
                             key("shutdown_now", KeyType::command), key("stop", KeyType::command),
                             key("reset", KeyType::command), key("restart", KeyType::command),
                             key("running_states", KeyType::text, true), uint_key("timeout", 1, max_delay)}};
        if (kind == ProgramKind::vmd) {
            profile.keys.push_back(key("run_as", KeyType::text));
        }
        s.push_back(profile);
        if (kind == ProgramKind::hyperv) {
            s.push_back({"hyperv",
                         "HyperV",
                         ArgKind::none,
                         {key("enabled", KeyType::boolean), uint_key("timeout", 1, max_delay)}});
        } else {
            s.push_back(
                {"libvirt",
                 "Libvirt",
                 ArgKind::none,
                 {key("enabled", KeyType::boolean), key("uri", KeyType::text), uint_key("timeout", 1, max_delay)}});
        }
        s.push_back(
            {"docker",
             "Docker",
             ArgKind::none,
             {key("enabled", KeyType::boolean), key("socket", KeyType::text), uint_key("timeout", 1, max_delay)}});
    }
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
    Loader(const IniDocument& doc, ProgramKind kind) : doc_(doc), kind_(kind) {}

    ConfigLoad run()
    {
        result_.config = default_config();
        std::set<std::string> mac_sections;
        for (const auto& section : doc_.sections) {
            const auto* info = find_section(kind_, section.name);
            if (info == nullptr) {
                error("err_cfg_unknown_section", section.location, {section.name});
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
                if (!mac_sections.insert(arg).second) {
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
        for (const auto& p : c.profiles) {
            if (p.list.empty()) {
                result_.errors.push_back(make_error("err_cfg_profile_incomplete", {p.name}));
            }
        }
    }

    const IniDocument& doc_;
    ProgramKind kind_;
    ConfigLoad result_;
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

std::string_view program_name(ProgramKind kind)
{
    static constexpr std::string_view names[] = {"wolng-vmd", "wolng-vmd", "wolng-relay", "wolng-hostd"};
    return names[static_cast<std::size_t>(kind)];
}

std::string_view service_key_name(ProgramKind kind)
{
    static constexpr std::string_view names[] = {"VM", "VM", "Relay", "Host"};
    return names[static_cast<std::size_t>(kind)];
}

bool has_relay(ProgramKind kind)
{
    return kind != ProgramKind::hostd;
}

const std::vector<SectionInfo>& config_schema(ProgramKind kind)
{
    static const std::vector<SectionInfo> schemas[] = {
        build_schema(ProgramKind::hyperv),
        build_schema(ProgramKind::vmd),
        build_schema(ProgramKind::relay),
        build_schema(ProgramKind::hostd),
    };
    return schemas[static_cast<std::size_t>(kind)];
}

const SectionInfo* find_section(ProgramKind kind, std::string_view name)
{
    for (const auto& s : config_schema(kind)) {
        if (s.name == name) {
            return &s;
        }
    }
    return nullptr;
}

const KeyInfo* find_key(const SectionInfo& section, std::string_view key)
{
    for (const auto& k : section.keys) {
        if (k.name == key) {
            return &k;
        }
    }
    return nullptr;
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
    return error_id == "err_cfg_protect_empty" || error_id == "err_cfg_profile_incomplete";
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

ServiceConfig default_config()
{
    ServiceConfig c;
    c.listen.push_back(*parse_listen("9"));
    return c;
}

ConfigLoad load_config(const IniDocument& document, ProgramKind kind)
{
    return Loader(document, kind).run();
}

std::string format_config(const ServiceConfig& c, ProgramKind kind)
{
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
    if (kind != ProgramKind::hostd) {
        lines.push_back("enabled = " + yes_no(c.host_enabled));
    }
    for (const auto& m : c.host_macs) {
        lines.push_back("mac = " + format_mac(m));
    }
    lines.push_back("shutdown_delay = " + std::to_string(c.host_shutdown_delay));
    lines.push_back("restart_delay = " + std::to_string(c.host_restart_delay));
    append_section(out, "host", lines);

    if (has_relay(kind)) {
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

    if (kind == ProgramKind::hyperv || kind == ProgramKind::vmd) {
        lines.clear();
        lines.push_back("cache_ttl = " + std::to_string(c.cache_ttl));
        lines.push_back("shutdown_delay = " + std::to_string(c.machine_shutdown_delay));
        lines.push_back("restart_delay = " + std::to_string(c.machine_restart_delay));
        append_section(out, "machines", lines);
        lines.clear();
        if (kind == ProgramKind::hyperv) {
            lines.push_back("enabled = " + yes_no(c.hyperv_enabled.value_or(true)));
            lines.push_back("timeout = " + std::to_string(c.hyperv_timeout));
            append_section(out, "hyperv", lines);
        } else {
            lines.push_back("enabled = " + yes_no(c.libvirt_enabled.value_or(true)));
            lines.push_back("uri = " + c.libvirt_uri);
            lines.push_back("timeout = " + std::to_string(c.libvirt_timeout));
            append_section(out, "libvirt", lines);
        }
        lines.clear();
        lines.push_back("enabled = " + yes_no(c.docker_enabled.value_or(true)));
        lines.push_back("socket = " + c.docker_socket);
        lines.push_back("timeout = " + std::to_string(c.docker_timeout));
        append_section(out, "docker", lines);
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

    for (const auto& m : c.macs) {
        lines.clear();
        if (m.shutdown_delay) {
            lines.push_back("shutdown_delay = " + std::to_string(*m.shutdown_delay));
        }
        if (m.restart_delay) {
            lines.push_back("restart_delay = " + std::to_string(*m.restart_delay));
        }
        if (m.forward) {
            for (const auto& f : *m.forward) {
                lines.push_back("forward = " + f.text);
            }
        }
        if (m.strip_password) {
            lines.push_back("strip_password = " + yes_no(*m.strip_password));
        }
        append_section(out, "mac " + format_mac(m.mac), lines);
    }
    return out;
}

std::vector<std::string> changed_sections(const ServiceConfig& before, const ServiceConfig& after, ProgramKind kind)
{
    const auto a = sections_of(format_config(before, kind));
    const auto b = sections_of(format_config(after, kind));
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
