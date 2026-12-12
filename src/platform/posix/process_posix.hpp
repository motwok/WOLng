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

#include <sys/types.h>

#include <memory>
#include <string>
#include <vector>

namespace wolng {

// Everything a child started with run_as needs, prepared before fork (BM-5).
struct ChildPlan {
    std::string path; // resolved over PATH
    std::vector<std::string> args;
    std::vector<std::string> env; // service environment with HOME of the user
    std::vector<char*> arg_ptrs;
    std::vector<char*> env_ptrs;
    uid_t uid = 0;
    gid_t gid = 0;
    std::vector<gid_t> groups;
    int null_fd = -1;
    int out_fd = -1;
    int err_fd = -1;
    int report_fd = -1; // errno of a failed exec
};

Expected<std::unique_ptr<ChildPlan>> child_plan(const std::string& user, const std::vector<std::string>& argv);

// Child side after fork: redirect, drop to the user, exec; on failure report errno and _exit(127).
void exec_child(const ChildPlan& plan);

} // namespace wolng
