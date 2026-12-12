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
#include "core/log.hpp"
#include "core/mac.hpp"
#include "core/net.hpp"
#include "core/profile.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace wolng {

// The service of all modules (E-88).
inline constexpr std::string_view daemon_name = "wolngd";

// Names of the modules this release knows (MOD-1, MOD-6); loaded ones are a subset.
using ModuleNames = std::set<std::string, std::less<>>;
const std::vector<std::string_view>& release_modules();
// All modules of the release, e.g. for tests and config check without a running service.
ModuleNames all_modules();
// Default priority (MOD-2); profiles have the one of "command".
std::uint32_t default_priority(std::string_view module);

enum class KeyType : std::uint8_t { boolean, uinteger, level, listen, mac, forward, protect_mode, text, command };

enum class ArgKind : std::uint8_t { none, mac, name };

struct KeyInfo {
    std::string_view name;
    KeyType type;
    bool list;
    std::uint64_t min;
    std::uint64_t max;
    std::string_view module; // owner, if not the module(s) of the section
};

struct SectionInfo {
    std::string_view name;
    std::string_view registry_name;
    ArgKind arg;
    std::vector<KeyInfo> keys;
    std::vector<std::string_view> modules; // owners; empty: the core
    bool any_key = false;                  // keys are names ([priority]); keys[0] gives the type
};

// Sections and keys of the release (spec 8.2, 8.3).
const std::vector<SectionInfo>& config_schema();
const SectionInfo* find_section(std::string_view name);
// For any_key sections the template key, whatever the name.
const KeyInfo* find_key(const SectionInfo& section, std::string_view key);
// Whether a section or key belongs to a loaded module (MOD-6).
bool is_loaded(const SectionInfo& section, const ModuleNames& loaded);
bool is_loaded(const SectionInfo& section, const KeyInfo& key, const ModuleNames& loaded);

// Canonical form of a section argument (MACs canonical, names unchanged); nullopt if invalid.
std::optional<std::string> canonical_arg(ArgKind kind, std::string_view arg);

// Docker socket or named pipe of the OS (DK-1).
std::string default_docker_socket();

enum class ProtectMode : std::uint8_t { off, include, exclude };

struct MacSettings {
    Mac mac{};
    std::optional<std::uint32_t> shutdown_delay;
    std::optional<std::uint32_t> restart_delay;
    std::optional<std::vector<ForwardEntry>> forward;
    std::optional<bool> strip_password;
};

// [multiplex <name>] (MUX-1).
struct MultiplexGroup {
    std::string name;
    std::optional<Mac> mac;
    std::vector<std::string> targets; // target ids, names or MACs (TGT-3)

    std::string id() const { return "multiplex:" + name; }
    bool operator==(const MultiplexGroup&) const = default;
};

// The group a target of a group names: by name, multiplex:<name> or MAC (MUX-2); nullptr if none.
const MultiplexGroup* find_group(const std::vector<MultiplexGroup>& groups, std::string_view target);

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

    std::uint32_t cache_ttl = 10;
    std::uint32_t machine_shutdown_delay = 60;
    std::uint32_t machine_restart_delay = 60;
    std::vector<Profile> profiles;
    std::vector<MultiplexGroup> multiplex;
    // Native platforms (MACH-1): unset enabled = on, but not named in the configuration.
    std::optional<bool> hyperv_enabled;
    std::uint32_t hyperv_timeout = 120;
    std::optional<bool> libvirt_enabled;
    std::string libvirt_uri = "qemu:///system";
    std::uint32_t libvirt_timeout = 60;
    std::optional<bool> docker_enabled;
    std::optional<bool> compose_enabled;
    std::vector<std::string> compose_stacks;        // COMP-2
    std::string compose_command = "docker compose"; // COMP-1
    std::string docker_socket = default_docker_socket();
    std::uint32_t docker_timeout = 60;
    std::uint32_t docker_update_timeout = 600; // UPD-1
    std::optional<bool> portainer_enabled;
    std::string portainer_url;                   // PORT-1, empty: no targets
    std::string portainer_api_key = "portainer"; // name of the secret (PORT-2)
    bool portainer_verify_tls = true;
    std::uint32_t portainer_timeout = 60;
    std::uint32_t portainer_update_timeout = 600;

    // [priority]: module or profile name -> 0..1000 (MOD-2)
    std::map<std::string, std::uint32_t> priority;

    const MacSettings* find_mac(const Mac& mac) const;
    // Effective priority of a module, or of a profile (MOD-2).
    std::uint32_t priority_of(std::string_view module) const;
    std::uint32_t profile_priority(std::string_view profile) const;
};

ServiceConfig default_config();

struct ConfigLoad {
    ServiceConfig config;
    std::vector<Error> errors;
    // Sections and keys of modules that are not loaded: "<section>" or "<section> <key>" (MOD-6).
    std::vector<std::string> unused;
};

ConfigLoad load_config(const IniDocument& document, const ModuleNames& loaded);

// Errors of rules across keys, which config set does not check (protect_mode/protect, profile without list).
bool is_cross_key_rule(std::string_view error_id);

// Effective configuration with all defaults, as INI (config show).
std::string format_config(const ServiceConfig& config, const ModuleNames& loaded);

// Names of the sections whose effective values differ (config_reloaded).
std::vector<std::string> changed_sections(const ServiceConfig& before, const ServiceConfig& after,
                                          const ModuleNames& loaded);

} // namespace wolng
