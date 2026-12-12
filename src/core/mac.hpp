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
