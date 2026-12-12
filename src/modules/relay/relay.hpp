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

#include "sdk/module.hpp"

#include <chrono>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace wolng {

// The module relay: forwarding with protection, rate limit, loop protection and password stripping
// (spec 15). Every claim is raw (RL-2); the default priority is the lowest (MOD-2).
class Relay final : public Module {
public:
    using Resolver = std::function<Expected<IpAddress>(const std::string& host)>;

    Relay(ModuleHost& host, std::unique_ptr<UdpSender> sender, Resolver resolver);
    ~Relay() override;

    const std::string& name() const override { return name_; }
    void configure(const ServiceConfig& config) override;
    std::optional<Claim> claims(const Mac& mac) override;
    void ask(const Mac& mac, std::function<void(std::optional<Claim>)> done) override;
    bool supports(const Target&, Action, bool) const override { return true; }
    void perform(const Target&, const Mac&, const Request&, std::function<void(Outcome)> done) override;
    void handle(const Datagram& d, const PacketParse& parse, Event event) override;
    void list(std::function<void(Expected<std::vector<Target>>)> done) override;
    void state(const Target&, std::function<void(Expected<std::string>)> done) override;

private:
    struct Shared {
        std::mutex mutex;
        EventLoop* loop = nullptr;
    };

    const std::vector<ForwardEntry>* targets_of(const Mac& mac) const;
    static Claim claim(const Mac& mac);
    bool is_own_address(const IpAddress& ip) const;
    bool is_protected(const Mac& mac) const;
    bool is_duplicate(const std::vector<std::uint8_t>& payload);
    void send_to(const ForwardEntry& target, std::vector<std::uint8_t> payload, Event event);
    void send_now(const IpAddress& ip, const ForwardEntry& target, const std::vector<std::uint8_t>& payload,
                  Event event);

    std::string name_ = "relay";
    ModuleHost& host_;
    std::unique_ptr<UdpSender> sender_;
    Resolver resolver_;
    ServiceConfig config_;
    KeyedBuckets forward_buckets_;
    std::map<std::size_t, SteadyTime> recent_;
    std::list<std::size_t> recent_order_;
    std::shared_ptr<Shared> shared_;
};

// The relay with the sockets and name resolution of the OS.
std::unique_ptr<Module> make_relay_module(ModuleHost& host);

} // namespace wolng
