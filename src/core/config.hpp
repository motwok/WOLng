// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "core/expected.hpp"
#include "core/ini.hpp"
#include "core/log.hpp"
#include "core/mac.hpp"
#include "core/net.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace wolng {

enum class ProgramKind : std::uint8_t { hyperv, vmd, relay, hostd };

std::string_view program_name(ProgramKind kind);     // wolng-hyperv, ...
std::string_view service_key_name(ProgramKind kind); // HyperV, VM, Relay, Host (registry)

enum class KeyType : std::uint8_t { boolean, uinteger, level, listen, mac, forward, protect_mode };

enum class ArgKind : std::uint8_t { none, mac, name };

struct KeyInfo {
    std::string_view name;
    KeyType type;
    bool list;
    std::uint64_t min;
    std::uint64_t max;
};

struct SectionInfo {
    std::string_view name;
    std::string_view registry_name;
    ArgKind arg;
    std::vector<KeyInfo> keys;
};

// Sections and keys a program accepts (spec 8.2, 8.3).
const std::vector<SectionInfo>& config_schema(ProgramKind kind);
const SectionInfo* find_section(ProgramKind kind, std::string_view name);
const KeyInfo* find_key(const SectionInfo& section, std::string_view key);

// Canonical form of a section argument (MACs canonical, names unchanged); nullopt if invalid.
std::optional<std::string> canonical_arg(ArgKind kind, std::string_view arg);

enum class ProtectMode : std::uint8_t { off, include, exclude };

struct MacSettings {
    Mac mac{};
    std::optional<std::uint32_t> shutdown_delay;
    std::optional<std::uint32_t> restart_delay;
    std::optional<std::vector<ForwardEntry>> forward;
    std::optional<bool> strip_password;
};

struct ServiceConfig {
    std::vector<ListenEntry> listen;
    bool rebind = true;
    std::uint32_t totp_window = 1;
    std::uint32_t max_failures_per_minute = 10;
    std::uint32_t max_failures_total_per_minute = 30;
    Level log_level = Level::info;

    bool host_enabled = true;
    std::vector<Mac> host_macs; // empty: all MACs of the computer (HOST-1)
    std::uint32_t host_shutdown_delay = 60;
    std::uint32_t host_restart_delay = 60;

    std::vector<MacSettings> macs;

    std::vector<ForwardEntry> forward;
    bool forward_unknown = true;
    bool strip_password = false;
    ProtectMode protect_mode = ProtectMode::off;
    std::vector<Mac> protect;
    std::uint32_t forward_rate = 10;
    std::uint32_t forward_burst = 20;
    std::uint32_t dedup_window = 2;

    const MacSettings* find_mac(const Mac& mac) const;
};

ServiceConfig default_config();

struct ConfigLoad {
    ServiceConfig config;
    std::vector<Error> errors;
};

ConfigLoad load_config(const IniDocument& document, ProgramKind kind);

// Effective configuration with all defaults, as INI (config show).
std::string format_config(const ServiceConfig& config, ProgramKind kind);

// Names of the sections whose effective values differ (config_reloaded).
std::vector<std::string> changed_sections(const ServiceConfig& before, const ServiceConfig& after, ProgramKind kind);

} // namespace wolng
