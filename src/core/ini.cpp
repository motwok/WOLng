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

#include "core/ini.hpp"

#include "core/text.hpp"

#include <optional>

namespace wolng {

namespace {

std::vector<std::string_view> split_lines(std::string_view text)
{
    std::vector<std::string_view> lines;
    while (!text.empty()) {
        const auto nl = text.find('\n');
        if (nl == std::string_view::npos) {
            lines.push_back(text);
            break;
        }
        lines.push_back(text.substr(0, nl));
        text.remove_prefix(nl + 1);
    }
    return lines;
}

bool is_comment(std::string_view line)
{
    return !line.empty() && (line.front() == '#' || line.front() == ';');
}

struct Header {
    std::string name;
    std::string arg;
};

std::optional<Header> parse_header(std::string_view line)
{
    if (line.size() < 3 || line.front() != '[' || line.back() != ']') {
        return std::nullopt;
    }
    const auto inner = trim(line.substr(1, line.size() - 2));
    const auto space = inner.find_first_of(" \t");
    Header h;
    h.name = std::string(inner.substr(0, space));
    if (space != std::string_view::npos) {
        h.arg = std::string(trim(inner.substr(space)));
    }
    if (h.name.empty()) {
        return std::nullopt;
    }
    return h;
}

// Key of an entry line, or empty for headers, comments and blank lines.
std::string_view entry_key(std::string_view raw)
{
    const auto line = trim(raw);
    if (line.empty() || is_comment(line) || line.front() == '[') {
        return {};
    }
    const auto eq = line.find('=');
    return eq == std::string_view::npos ? std::string_view{} : trim(line.substr(0, eq));
}

} // namespace

IniSection& IniDocument::add_section(std::string name, std::string arg)
{
    sections.push_back(IniSection{std::move(name), std::move(arg), {}, {}});
    return sections.back();
}

IniParse parse_ini(std::string_view text, std::string_view source)
{
    IniParse result;
    if (starts_with(text, "\xEF\xBB\xBF")) {
        text.remove_prefix(3);
    }
    const auto lines = split_lines(text);
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const auto location = std::string(source) + ":" + std::to_string(i + 1);
        const auto line = trim(lines[i]);
        if (line.empty() || is_comment(line)) {
            continue;
        }
        if (line.front() == '[') {
            const auto header = parse_header(line);
            if (!header) {
                result.errors.push_back(make_error("err_ini_bad_section", {location}));
                continue;
            }
            auto& section = result.document.add_section(header->name, header->arg);
            section.location = location;
            continue;
        }
        const auto eq = line.find('=');
        if (eq == std::string_view::npos || trim(line.substr(0, eq)).empty()) {
            result.errors.push_back(make_error("err_ini_bad_line", {location}));
            continue;
        }
        if (result.document.sections.empty()) {
            result.errors.push_back(make_error("err_ini_outside_section", {location}));
            continue;
        }
        result.document.sections.back().entries.push_back(
            IniEntry{std::string(trim(line.substr(0, eq))), std::string(trim(line.substr(eq + 1))), location});
    }
    return result;
}

std::string write_ini(const IniDocument& document)
{
    std::string out;
    for (const auto& section : document.sections) {
        if (!out.empty()) {
            out += '\n';
        }
        out += '[' + section.name;
        if (!section.arg.empty()) {
            out += ' ' + section.arg;
        }
        out += "]\n";
        for (const auto& e : section.entries) {
            out += e.key + " = " + e.value + '\n';
        }
    }
    return out;
}

std::string ini_set(std::string_view text, std::string_view section, std::string_view arg, std::string_view key,
                    const std::vector<std::string>& values, const ArgEquals& arg_equals)
{
    const std::string eol = text.find("\r\n") != std::string_view::npos ? "\r\n" : "\n";
    std::vector<std::string> lines;
    for (auto l : split_lines(text)) {
        if (!l.empty() && l.back() == '\r') {
            l.remove_suffix(1);
        }
        lines.emplace_back(l);
    }
    std::vector<std::string> new_lines;
    for (const auto& v : values) {
        new_lines.push_back(std::string(key) + " = " + v);
    }

    // Locate the section: [begin, end) are its body lines.
    std::optional<std::size_t> begin;
    std::size_t end = lines.size();
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const auto header = parse_header(trim(lines[i]));
        if (!header) {
            continue;
        }
        if (begin) {
            end = i;
            break;
        }
        if (header->name == section && arg_equals(header->arg, arg)) {
            begin = i + 1;
        }
    }

    if (!begin) {
        if (new_lines.empty()) {
            return std::string(text);
        }
        if (!lines.empty() && !trim(lines.back()).empty()) {
            lines.emplace_back();
        }
        lines.push_back("[" + std::string(section) + (arg.empty() ? "" : " " + std::string(arg)) + "]");
        lines.insert(lines.end(), new_lines.begin(), new_lines.end());
    } else {
        std::optional<std::size_t> first;
        for (std::size_t i = end; i-- > *begin;) {
            if (entry_key(lines[i]) == key) {
                lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(i));
                --end;
                first = i;
            }
        }
        std::size_t at = end;
        if (first) {
            at = *first;
        } else {
            while (at > *begin && trim(lines[at - 1]).empty()) {
                --at;
            }
        }
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(at), new_lines.begin(), new_lines.end());
    }

    std::string out;
    for (const auto& l : lines) {
        out += l + eol;
    }
    return out;
}

} // namespace wolng
