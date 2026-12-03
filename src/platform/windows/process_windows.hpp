// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <string>
#include <vector>

namespace wolng {

// Command line quoted after the MSVCRT rules (BM-5).
std::string windows_command_line(const std::vector<std::string>& argv);

} // namespace wolng
