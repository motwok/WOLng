// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "core/message.hpp"

#include <memory>
#include <string>

namespace wolng {

// gettext with domain wolng below locale_dir (L10N-2).
std::unique_ptr<Translator> make_gettext_translator(const std::string& locale_dir);

} // namespace wolng
