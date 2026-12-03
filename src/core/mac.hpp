// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace wolng {

using Mac = std::array<std::uint8_t, 6>;

// AA:BB:CC:DD:EE:FF, AA-BB-CC-DD-EE-FF, AABB.CCDD.EEFF or AABBCCDDEEFF, any case.
std::optional<Mac> parse_mac(std::string_view text);

// Canonical form AA:BB:CC:DD:EE:FF.
std::string format_mac(const Mac& mac);

// Registry subkey form AA-BB-CC-DD-EE-FF.
std::string format_mac_dashes(const Mac& mac);

// Neither 00:00:00:00:00:00 nor FF:FF:FF:FF:FF:FF.
bool is_usable_mac(const Mac& mac);

} // namespace wolng
