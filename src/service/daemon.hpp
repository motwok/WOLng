// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "service/cli.hpp"
#include "service/receiver.hpp"

#include <functional>
#include <memory>

namespace wolng {

using ExtensionFactory = std::function<std::unique_ptr<ReceiverExtension>(EventLoop& loop, ProcessRunner& runner,
                                                                          Logger& log, const Translator* translator)>;

// run (foreground) or service mode of W1 - W4 with the OS platform (CLI-1, SVC-5).
int run_daemon(ProgramKind kind, const RunOptions& options, bool service_mode, const ExtensionFactory& extension);

// Command line environment backed by the OS platform.
ServiceCliEnv platform_cli_env(ProgramKind kind, const ExtensionFactory& extension);

// main() of a service program.
int service_main(ProgramKind kind, int argc, char** argv, const ExtensionFactory& extension = {},
                 const std::function<void(ServiceCliEnv&)>& customize = {});

} // namespace wolng
