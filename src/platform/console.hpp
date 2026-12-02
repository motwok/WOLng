// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "core/expected.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace wolng {

// UTF-8 console output (Windows code page), no-op elsewhere.
void init_console();

// Arguments without the program name, UTF-8 (Windows: from the wide command line).
std::vector<std::string> command_line_args(int argc, char** argv);

// Everything on standard input (key set ... -).
std::string read_all_stdin();

// Blocks until the given Unix time (SD-8).
void sleep_until_unix(std::int64_t unix_time);

// Default sender file (SD-3).
std::string default_sender_config();

// Reads a file that only the user may access (SD-4); a missing file is an empty string.
Expected<std::string> read_private_file(const std::string& path);

// Creates or replaces the file with rights only for the user (SD-4).
Status write_private_file(const std::string& path, const std::string& content);

} // namespace wolng
