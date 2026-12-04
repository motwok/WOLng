// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "core/config.hpp"
#include "core/keys.hpp"
#include "core/log.hpp"
#include "core/message.hpp"
#include "platform/platform.hpp"
#include "sdk/module.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <vector>

namespace wolng {

struct RunOptions {
    std::string config_file;
    std::optional<Level> level;
};

struct TargetInfo {
    std::string id;
    std::string name;
    std::vector<Mac> macs;
    bool present = true;
};

// Targets of one module or profile, loaded fresh (CLI-5, TGT-3).
struct ModuleListing {
    std::string module;
    std::optional<Error> error;                          // set: unavailable
    std::vector<std::pair<Target, std::string>> targets; // target and state
};

// A module for module list (CLI-7); skipped modules carry the reason.
struct ModuleInfo {
    std::string name;
    std::string version;
    std::optional<Error> skipped;
};

// Everything the command line of wolngd needs from the outside (spec 18).
struct ServiceCliEnv {
    bool config_option = true; // run -config (Linux/macOS only, CLI-2)
    std::function<std::unique_ptr<ServiceStore>(const std::string& config_file)> make_store;
    std::function<bool()> is_admin;
    std::function<void(std::span<std::uint8_t>)> random;
    std::function<std::string()> host_name;
    std::function<std::string()> read_stdin;
    std::function<int(const RunOptions&)> run;
    std::function<int()> service;
    // Built-in and loaded modules, then skipped ones (MOD-6, CLI-7).
    std::function<std::vector<ModuleInfo>()> modules;
    // Loads the targets of all modules of a configuration (target scan, TGT-3, TGT-4).
    std::function<std::vector<ModuleListing>(const ServiceConfig& config, const SecretMap& secrets)> scan;
    const Translator* translator = nullptr;
    std::ostream* out = nullptr;
    std::ostream* err = nullptr;
};

int service_cli(const std::vector<std::string>& args, ServiceCliEnv& env);

// Loads targets and their states of configured modules; runs the loop until all have answered.
std::vector<ModuleListing> scan_modules(const std::vector<Module*>& modules, EventLoop& loop,
                                        const Translator* translator);

// otpauth URI of a generated key (KEY-3).
std::string otpauth_uri(const std::string& host, std::uint32_t keyid, const std::string& base32);

} // namespace wolng
