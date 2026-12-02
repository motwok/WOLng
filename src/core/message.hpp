// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "core/expected.hpp"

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

// Template from the translator, else en-US, formatted with the arguments.
std::string render(const Translator* translator, std::string_view id, const std::vector<std::string>& args = {});
std::string render(const Translator* translator, const Error& error);

} // namespace wolng
