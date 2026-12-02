// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace wolng {

enum class Family : std::uint8_t { v4, v6 };

struct IpAddress {
    Family family = Family::v4;
    std::array<std::uint8_t, 16> bytes{}; // IPv4 uses the first four bytes

    bool operator==(const IpAddress&) const = default;
};

std::optional<IpAddress> parse_ip(std::string_view text);
std::string format_ip(const IpAddress& ip);
IpAddress ipv4(std::uint8_t a, std::uint8_t b, std::uint8_t c, std::uint8_t d);
bool is_limited_broadcast(const IpAddress& ip);

struct Cidr {
    IpAddress network;
    std::uint8_t prefix = 0;

    bool contains(const IpAddress& ip) const;
    bool operator==(const Cidr&) const = default;
};

std::optional<Cidr> parse_cidr(std::string_view text);

// Directed broadcast address of an interface address with the given prefix length (IPv4 only).
IpAddress directed_broadcast(const IpAddress& address, std::uint8_t prefix);

// NET-1 binding of a listen entry.
struct Binding {
    enum class Kind : std::uint8_t { none, address, interface_name, interface_index, network };
    Kind kind = Kind::none;
    IpAddress address;
    Cidr network;
    std::string name;
    std::uint32_t index = 0;
};

struct ListenEntry {
    std::uint16_t port = 9;
    Binding binding;
    std::string text;
};

// "<port>" or "<port> @ <address|interface|ifindex|cidr>"
std::optional<ListenEntry> parse_listen(std::string_view text);

struct HostPort {
    std::string host;            // literal text of the host part
    std::optional<IpAddress> ip; // set when the host is an address literal
    std::optional<std::uint16_t> port;
};

bool is_valid_hostname(std::string_view host);

// Sender address (SD-1): IPv4, [IPv6] or bare IPv6, or a host name; optional ":port".
std::optional<HostPort> parse_address(std::string_view text);

struct ForwardEntry {
    HostPort destination; // port always set
    std::string interface;
    std::string text;
};

// RL-1: "<IPv4>:<port>", "[<IPv6>]:<port>" or "<host>:<port>", optional "@ <interface>".
std::optional<ForwardEntry> parse_forward(std::string_view text);

std::optional<std::uint16_t> parse_port(std::string_view text);

} // namespace wolng
