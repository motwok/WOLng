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

#include "core/mac.hpp"

#include "core/text.hpp"

namespace wolng {

namespace {

int hex_value(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

std::optional<Mac> parse_hex12(std::string_view hex)
{
    Mac mac{};
    for (std::size_t i = 0; i < 6; ++i) {
        const int hi = hex_value(hex[2 * i]);
        const int lo = hex_value(hex[2 * i + 1]);
        if (hi < 0 || lo < 0) {
            return std::nullopt;
        }
        mac[i] = static_cast<std::uint8_t>(hi * 16 + lo);
    }
    return mac;
}

// Groups of `group` hex digits separated by `sep`; the caller checked the total length.
std::optional<Mac> parse_grouped(std::string_view text, char sep, std::size_t group)
{
    std::string hex;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if ((i + 1) % (group + 1) == 0) {
            if (text[i] != sep) {
                return std::nullopt;
            }
        } else {
            hex.push_back(text[i]);
        }
    }
    return parse_hex12(hex);
}

} // namespace

std::optional<Mac> parse_mac(std::string_view text)
{
    text = trim(text);
    if (text.size() == 12) {
        return parse_hex12(text);
    }
    if (text.size() == 14) {
        return parse_grouped(text, '.', 4);
    }
    if (text.size() == 17) {
        return parse_grouped(text, text[2] == '-' ? '-' : ':', 2);
    }
    return std::nullopt;
}

std::string format_mac(const Mac& mac)
{
    std::string out;
    for (std::size_t i = 0; i < mac.size(); ++i) {
        if (i != 0) {
            out.push_back(':');
        }
        out += hex_byte(mac[i]);
    }
    return out;
}

std::string format_mac_dashes(const Mac& mac)
{
    std::string out = format_mac(mac);
    for (char& c : out) {
        if (c == ':') {
            c = '-';
        }
    }
    return out;
}

bool is_usable_mac(const Mac& mac)
{
    bool all_zero = true;
    bool all_ff = true;
    for (auto b : mac) {
        all_zero = all_zero && b == 0x00;
        all_ff = all_ff && b == 0xFF;
    }
    return !all_zero && !all_ff;
}

} // namespace wolng
