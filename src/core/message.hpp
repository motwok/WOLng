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

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace wolng {

// Looks up a message template in the catalog of the user's language (L10N-2).
class Translator {
public:
    virtual ~Translator() = default;
    virtual std::optional<std::string> lookup(std::string_view id) const = 0;
};

// Replaces {1} .. {9} with the arguments.
std::string format_text(std::string_view tmpl, const std::vector<std::string>& args);

// The en-US template compiled into the program (L10N-3 fallback); the id itself if unknown.
std::string builtin_text(std::string_view id);

// Position of the id in en-US.po; Windows message ids are catalog_message_base + position (L10N-2).
inline constexpr unsigned catalog_message_base = 10000;
std::optional<std::size_t> builtin_index(std::string_view id);

// Template from the translator, else en-US, formatted with the arguments.
std::string render(const Translator* translator, std::string_view id, const std::vector<std::string>& args = {});
std::string render(const Translator* translator, const Error& error);

} // namespace wolng
