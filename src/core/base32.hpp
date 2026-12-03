// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace wolng {

// RFC 4648 Base32, upper case, no padding.
std::string base32_encode(std::span<const std::uint8_t> data);

// Case-insensitive; spaces anywhere and '=' at the end are ignored; anything else fails.
std::optional<std::vector<std::uint8_t>> base32_decode(std::string_view text);

} // namespace wolng
