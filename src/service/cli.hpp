// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "core/config.hpp"
#include "core/log.hpp"
#include "core/message.hpp"
#include "core/profile.hpp"
#include "platform/platform.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <ostream>
#include <set>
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

// Machines of one platform for machine list and target resolution (CLI-5, TGT-3).
struct MachineListing {
    std::string platform;
    std::optional<Error> error;                            // set: unavailable
    std::vector<std::pair<Machine, std::string>> machines; // machine and state
};

// Everything the command line of a service needs from the outside (spec 18).
struct ServiceCliEnv {
    ProgramKind kind = ProgramKind::hostd;
    bool config_option = true; // run -config (Linux/macOS only, CLI-2)
    std::function<std::unique_ptr<ServiceStore>(const std::string& config_file)> make_store;
    std::function<bool()> is_admin;
    std::function<void(std::span<std::uint8_t>)> random;
    std::function<std::string()> host_name;
    std::function<std::set<Mac>()> host_macs;
    std::function<std::string()> read_stdin;
    std::function<int(const RunOptions&)> run;
    std::function<int()> service;
    // Resolves user input to a target (TGT-3); the default handles "host" and, for the relay, MACs.
    std::function<Expected<TargetInfo>(const std::string& input)> resolve_target;
    // Describes a stored target id for target list (name, MACs, ok/missing).
    std::function<TargetInfo(const std::string& id)> describe_target;
    // W1/W2: loads all platforms of a configuration (machine list, TGT-3, TGT-4).
    std::function<std::vector<MachineListing>(const ServiceConfig& config)> list_machines;
    const Translator* translator = nullptr;
    std::ostream* out = nullptr;
    std::ostream* err = nullptr;
};

int service_cli(const std::vector<std::string>& args, ServiceCliEnv& env);

// otpauth URI of a generated key (KEY-3).
std::string otpauth_uri(const std::string& host, std::uint32_t keyid, const std::string& base32);

} // namespace wolng
