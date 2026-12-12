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

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace wolng {

struct IniEntry {
    std::string key;
    std::string value;
    std::string location; // "file:line" or registry path, for error messages
};

struct IniSection {
    std::string name;
    std::string arg;
    std::string location;
    std::vector<IniEntry> entries;
};

struct IniDocument {
    std::vector<IniSection> sections;

    IniSection& add_section(std::string name, std::string arg = {});
};

struct IniParse {
    IniDocument document;
    std::vector<Error> errors;
};

// CFG-2 syntax; a BOM at the start is skipped.
IniParse parse_ini(std::string_view text, std::string_view source);

// Serializes a document without comments ("[name arg]" and "key = value").
std::string write_ini(const IniDocument& document);

// Compares section arguments, e.g. MACs in any notation.
using ArgEquals = std::function<bool(std::string_view, std::string_view)>;

// CFG-4: replaces all lines of `key` in the section with one line per value (at the position of the
// first one), or appends them at the end of the section, or appends the section at the end of the file.
// An empty value list removes the key. Comments, order and line endings are kept.
std::string ini_set(std::string_view text, std::string_view section, std::string_view arg, std::string_view key,
                    const std::vector<std::string>& values, const ArgEquals& arg_equals);

} // namespace wolng
