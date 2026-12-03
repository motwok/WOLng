// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace wolng {

std::string_view trim(std::string_view s);
std::string to_lower(std::string_view s);
std::string to_upper(std::string_view s);
bool iequals(std::string_view a, std::string_view b);
std::vector<std::string> split(std::string_view s, char sep);
bool starts_with(std::string_view s, std::string_view prefix);
std::string join(const std::vector<std::string>& parts, std::string_view sep);

// Decimal digits only, no sign, no whitespace, value <= max.
std::optional<std::uint64_t> parse_uint(std::string_view s, std::uint64_t max);

// yes/no, true/false, 1/0 (case-insensitive).
std::optional<bool> parse_bool(std::string_view s);

std::string hex_byte(std::uint8_t b);

// ISO 8601 in UTC, e.g. 2026-12-02T10:00:00Z.
std::string format_utc(std::int64_t unix_time);

} // namespace wolng
