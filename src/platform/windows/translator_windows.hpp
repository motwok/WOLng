// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "core/message.hpp"
#include "platform/windows/api.hpp"

#include <memory>

namespace wolng {

// Message table of the program in the given UI language, else its primary language (L10N-2, E-82).
std::unique_ptr<Translator> make_message_table_translator(LANGID language);

} // namespace wolng
