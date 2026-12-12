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

#include "core/message.hpp"

#include <algorithm>
#include <iterator>
#include <utility>

namespace wolng {

namespace {

constexpr std::pair<std::string_view, std::string_view> builtin_messages[] = {
#include "messages_en.inc"
};

} // namespace

std::string format_text(std::string_view tmpl, const std::vector<std::string>& args)
{
    std::string out;
    for (std::size_t i = 0; i < tmpl.size(); ++i) {
        if (tmpl[i] == '{' && i + 2 < tmpl.size() && tmpl[i + 1] >= '1' && tmpl[i + 1] <= '9' && tmpl[i + 2] == '}') {
            const auto index = static_cast<std::size_t>(tmpl[i + 1] - '1');
            if (index < args.size()) {
                out += args[index];
            }
            i += 2;
            continue;
        }
        out.push_back(tmpl[i]);
    }
    return out;
}

std::string builtin_text(std::string_view id)
{
    const auto it = std::find_if(std::begin(builtin_messages), std::end(builtin_messages),
                                 [id](const auto& entry) { return entry.first == id; });
    return it == std::end(builtin_messages) ? std::string(id) : std::string(it->second);
}

std::optional<std::size_t> builtin_index(std::string_view id)
{
    const auto it = std::find_if(std::begin(builtin_messages), std::end(builtin_messages),
                                 [id](const auto& entry) { return entry.first == id; });
    if (it == std::end(builtin_messages)) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(it - std::begin(builtin_messages));
}

std::string render(const Translator* translator, std::string_view id, const std::vector<std::string>& args)
{
    std::optional<std::string> tmpl;
    if (translator != nullptr) {
        tmpl = translator->lookup(id);
    }
    return format_text(tmpl ? *tmpl : builtin_text(id), args);
}

std::string render(const Translator* translator, const Error& error)
{
    return render(translator, error.id, error.args);
}

} // namespace wolng
