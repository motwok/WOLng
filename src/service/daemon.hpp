// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "service/cli.hpp"
#include "service/receiver.hpp"

namespace wolng {

// run (foreground) or service mode with the OS platform (CLI-1, SVC-5).
int run_daemon(const RunOptions& options, bool service_mode, const ModuleSet& modules);

// Command line environment backed by the OS platform.
ServiceCliEnv platform_cli_env(const ModuleSet& modules, const Translator* translator);

// Module host of the command line: console log of errors only, its own loop, no packets.
std::unique_ptr<ModuleHost> make_cli_module_host(const Translator* translator, SecretMap secrets);

// main() of wolngd.
int service_main(int argc, char** argv, const ModuleSet& modules);

} // namespace wolng
