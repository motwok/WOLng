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

#include "core/net.hpp"

#include "core/text.hpp"

#include <vector>

namespace wolng {

namespace {

std::optional<std::array<std::uint8_t, 4>> parse_ipv4(std::string_view text)
{
    const auto parts = split(text, '.');
    if (parts.size() != 4) {
        return std::nullopt;
    }
    std::array<std::uint8_t, 4> out{};
    for (std::size_t i = 0; i < 4; ++i) {
        const auto& p = parts[i];
        if (p.size() > 1 && p[0] == '0') {
            return std::nullopt;
        }
        const auto v = parse_uint(p, 255);
        if (!v) {
            return std::nullopt;
        }
        out[i] = static_cast<std::uint8_t>(*v);
    }
    return out;
}

int hex_digit(char c)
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

// Groups of one side of "::"; the last group may be a dotted IPv4 address if allowed.
bool parse_groups(std::string_view text, bool allow_v4, std::vector<std::uint16_t>& out)
{
    if (text.empty()) {
        return true;
    }
    const auto parts = split(text, ':');
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const auto& p = parts[i];
        if (allow_v4 && i + 1 == parts.size() && p.find('.') != std::string::npos) {
            const auto v4 = parse_ipv4(p);
            if (!v4) {
                return false;
            }
            out.push_back(static_cast<std::uint16_t>(((*v4)[0] << 8) | (*v4)[1]));
            out.push_back(static_cast<std::uint16_t>(((*v4)[2] << 8) | (*v4)[3]));
            continue;
        }
        if (p.empty() || p.size() > 4) {
            return false;
        }
        std::uint16_t value = 0;
        for (char c : p) {
            const int d = hex_digit(c);
            if (d < 0) {
                return false;
            }
            value = static_cast<std::uint16_t>((value << 4) | d);
        }
        out.push_back(value);
    }
    return true;
}

std::optional<std::array<std::uint8_t, 16>> parse_ipv6(std::string_view text)
{
    std::vector<std::uint16_t> head;
    std::vector<std::uint16_t> tail;
    const auto dc = text.find("::");
    if (dc == std::string_view::npos) {
        if (!parse_groups(text, true, head) || head.size() != 8) {
            return std::nullopt;
        }
    } else {
        const auto right = text.substr(dc + 2);
        if (right.find("::") != std::string_view::npos || !parse_groups(text.substr(0, dc), false, head) ||
            !parse_groups(right, true, tail) || head.size() + tail.size() > 7) {
            return std::nullopt;
        }
        head.resize(8 - tail.size(), 0);
        head.insert(head.end(), tail.begin(), tail.end());
    }
    std::array<std::uint8_t, 16> out{};
    for (std::size_t i = 0; i < 8; ++i) {
        out[2 * i] = static_cast<std::uint8_t>(head[i] >> 8);
        out[2 * i + 1] = static_cast<std::uint8_t>(head[i] & 0xFF);
    }
    return out;
}

std::string format_v4(const std::uint8_t* b)
{
    return std::to_string(b[0]) + "." + std::to_string(b[1]) + "." + std::to_string(b[2]) + "." + std::to_string(b[3]);
}

std::string hex16(std::uint16_t v)
{
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    bool started = false;
    for (int shift = 12; shift >= 0; shift -= 4) {
        const int d = (v >> shift) & 0xF;
        if (d != 0 || started || shift == 0) {
            out.push_back(digits[d]);
            started = true;
        }
    }
    return out;
}

std::string format_v6(const std::array<std::uint8_t, 16>& b)
{
    std::array<std::uint16_t, 8> g{};
    for (std::size_t i = 0; i < 8; ++i) {
        g[i] = static_cast<std::uint16_t>((b[2 * i] << 8) | b[2 * i + 1]);
    }
    if (g[0] == 0 && g[1] == 0 && g[2] == 0 && g[3] == 0 && g[4] == 0 && g[5] == 0xFFFF) {
        return "::ffff:" + format_v4(b.data() + 12);
    }
    // RFC 5952: compress the first longest run of at least two zero groups.
    int best_start = -1;
    int best_len = 1;
    for (int i = 0; i < 8;) {
        if (g[static_cast<std::size_t>(i)] != 0) {
            ++i;
            continue;
        }
        int j = i;
        while (j < 8 && g[static_cast<std::size_t>(j)] == 0) {
            ++j;
        }
        if (j - i > best_len) {
            best_start = i;
            best_len = j - i;
        }
        i = j;
    }
    std::string out;
    for (int i = 0; i < 8; ++i) {
        if (i == best_start) {
            out += "::";
            i += best_len - 1;
            continue;
        }
        if (!out.empty() && out.back() != ':') {
            out.push_back(':');
        }
        out += hex16(g[static_cast<std::size_t>(i)]);
    }
    return out;
}

} // namespace

std::optional<IpAddress> parse_ip(std::string_view text)
{
    IpAddress ip;
    if (text.find(':') == std::string_view::npos) {
        const auto v4 = parse_ipv4(text);
        if (!v4) {
            return std::nullopt;
        }
        ip.family = Family::v4;
        std::copy(v4->begin(), v4->end(), ip.bytes.begin());
        return ip;
    }
    const auto v6 = parse_ipv6(text);
    if (!v6) {
        return std::nullopt;
    }
    ip.family = Family::v6;
    ip.bytes = *v6;
    return ip;
}

std::string format_ip(const IpAddress& ip)
{
    return ip.family == Family::v4 ? format_v4(ip.bytes.data()) : format_v6(ip.bytes);
}

IpAddress ipv4(std::uint8_t a, std::uint8_t b, std::uint8_t c, std::uint8_t d)
{
    IpAddress ip;
    ip.bytes[0] = a;
    ip.bytes[1] = b;
    ip.bytes[2] = c;
    ip.bytes[3] = d;
    return ip;
}

bool is_limited_broadcast(const IpAddress& ip)
{
    return ip == ipv4(255, 255, 255, 255);
}

bool Cidr::contains(const IpAddress& ip) const
{
    if (ip.family != network.family) {
        return false;
    }
    int bits = prefix;
    for (std::size_t i = 0; bits > 0; ++i, bits -= 8) {
        const auto mask = static_cast<std::uint8_t>(bits >= 8 ? 0xFF : (0xFF << (8 - bits)) & 0xFF);
        if ((ip.bytes[i] & mask) != (network.bytes[i] & mask)) {
            return false;
        }
    }
    return true;
}

std::optional<Cidr> parse_cidr(std::string_view text)
{
    const auto slash = text.find('/');
    if (slash == std::string_view::npos) {
        return std::nullopt;
    }
    const auto ip = parse_ip(text.substr(0, slash));
    if (!ip) {
        return std::nullopt;
    }
    const auto prefix = parse_uint(text.substr(slash + 1), ip->family == Family::v4 ? 32 : 128);
    if (!prefix) {
        return std::nullopt;
    }
    return Cidr{*ip, static_cast<std::uint8_t>(*prefix)};
}

IpAddress directed_broadcast(const IpAddress& address, std::uint8_t prefix)
{
    IpAddress out = address;
    for (int bit = prefix; bit < 32; ++bit) {
        out.bytes[static_cast<std::size_t>(bit / 8)] |= static_cast<std::uint8_t>(0x80 >> (bit % 8));
    }
    return out;
}

std::optional<std::uint16_t> parse_port(std::string_view text)
{
    const auto v = parse_uint(text, 65535);
    if (!v || *v == 0) {
        return std::nullopt;
    }
    return static_cast<std::uint16_t>(*v);
}

std::optional<ListenEntry> parse_listen(std::string_view text)
{
    ListenEntry entry;
    entry.text = std::string(trim(text));
    std::string_view port_text = entry.text;
    const auto at = port_text.find('@');
    std::string_view bind_text;
    if (at != std::string_view::npos) {
        bind_text = trim(port_text.substr(at + 1));
        port_text = trim(port_text.substr(0, at));
        if (bind_text.empty()) {
            return std::nullopt;
        }
    }
    const auto port = parse_port(port_text);
    if (!port) {
        return std::nullopt;
    }
    entry.port = *port;
    if (bind_text.empty()) {
        return entry;
    }
    if (bind_text.find('/') != std::string_view::npos) {
        const auto net = parse_cidr(bind_text);
        if (!net) {
            return std::nullopt;
        }
        entry.binding.kind = Binding::Kind::network;
        entry.binding.network = *net;
    } else if (const auto ip = parse_ip(bind_text)) {
        entry.binding.kind = Binding::Kind::address;
        entry.binding.address = *ip;
    } else if (const auto index = parse_uint(bind_text, 0xFFFFFFFF)) {
        entry.binding.kind = Binding::Kind::interface_index;
        entry.binding.index = static_cast<std::uint32_t>(*index);
    } else {
        entry.binding.kind = Binding::Kind::interface_name;
        entry.binding.name = std::string(bind_text);
    }
    return entry;
}

bool is_valid_hostname(std::string_view host)
{
    if (host.empty() || host.size() > 253) {
        return false;
    }
    for (char c : host) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
                        c == '.' || c == '_';
        if (!ok) {
            return false;
        }
    }
    return true;
}

std::optional<HostPort> parse_address(std::string_view text)
{
    text = trim(text);
    HostPort out;
    if (!text.empty() && text.front() == '[') {
        const auto close = text.find(']');
        if (close == std::string_view::npos) {
            return std::nullopt;
        }
        const auto ip = parse_ip(text.substr(1, close - 1));
        if (!ip || ip->family != Family::v6) {
            return std::nullopt;
        }
        out.host = std::string(text.substr(1, close - 1));
        out.ip = ip;
        const auto rest = text.substr(close + 1);
        if (!rest.empty()) {
            if (rest.front() != ':') {
                return std::nullopt;
            }
            out.port = parse_port(rest.substr(1));
            if (!out.port) {
                return std::nullopt;
            }
        }
        return out;
    }
    if (const auto ip = parse_ip(text)) {
        out.host = std::string(text);
        out.ip = ip;
        return out;
    }
    const auto colon = text.find(':');
    std::string_view host = text;
    if (colon != std::string_view::npos) {
        if (text.find(':', colon + 1) != std::string_view::npos) {
            return std::nullopt;
        }
        host = text.substr(0, colon);
        out.port = parse_port(text.substr(colon + 1));
        if (!out.port) {
            return std::nullopt;
        }
    }
    out.ip = parse_ip(host);
    if (!out.ip && !is_valid_hostname(host)) {
        return std::nullopt;
    }
    out.host = std::string(host);
    return out;
}

std::optional<ForwardEntry> parse_forward(std::string_view text)
{
    ForwardEntry entry;
    entry.text = std::string(trim(text));
    std::string_view dest = entry.text;
    const auto at = dest.find('@');
    if (at != std::string_view::npos) {
        entry.iface = std::string(trim(dest.substr(at + 1)));
        dest = trim(dest.substr(0, at));
        if (entry.iface.empty()) {
            return std::nullopt;
        }
    }
    auto hp = parse_address(dest);
    if (!hp || !hp->port) {
        return std::nullopt;
    }
    entry.destination = *hp;
    return entry;
}

} // namespace wolng
