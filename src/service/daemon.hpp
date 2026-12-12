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
