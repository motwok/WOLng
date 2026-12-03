// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "service/receiver.hpp"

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

// W3: forwarding with protection, rate limit, loop protection and password stripping (RL-1 - RL-11).
class Relay final : public ReceiverExtension {
public:
    using Resolver = std::function<Expected<IpAddress>(const std::string& host)>;

    Relay(EventLoop& loop, std::unique_ptr<UdpSender> sender, Resolver resolver, const Clock& clock,
          const Translator* translator);
    ~Relay() override;

    void configure(const ServiceConfig& config, ReceiverContext& context) override;
    void handle(const Datagram& d, const PacketParse& parse, Event event, ReceiverContext& context) override;
    bool claims(const Mac&) const override { return false; }

private:
    struct Shared {
        std::mutex mutex;
        EventLoop* loop = nullptr;
    };

    bool is_own_address(const IpAddress& ip, const ReceiverContext& context) const;
    bool is_protected(const Mac& mac) const;
    bool is_duplicate(const std::vector<std::uint8_t>& payload);
    void send_to(const ForwardEntry& target, std::vector<std::uint8_t> payload, Event event, Logger& log);
    void send_now(const IpAddress& ip, const ForwardEntry& target, const std::vector<std::uint8_t>& payload,
                  Event event, Logger& log);

    EventLoop& loop_;
    std::unique_ptr<UdpSender> sender_;
    Resolver resolver_;
    const Clock& clock_;
    const Translator* translator_;
    ServiceConfig config_;
    KeyedBuckets forward_buckets_;
    std::map<std::size_t, SteadyTime> recent_;
    std::list<std::size_t> recent_order_;
    std::shared_ptr<Shared> shared_;
};

} // namespace wolng
