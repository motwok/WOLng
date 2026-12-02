// SPDX-License-Identifier: AGPL-3.0-or-later
#include "relay/relay.hpp"

#include "core/message.hpp"
#include "core/text.hpp"

#include <algorithm>
#include <thread>

namespace wolng {

namespace {

constexpr std::size_t dedup_capacity = 1024;

std::size_t payload_hash(const std::vector<std::uint8_t>& payload)
{
    // FNV-1a
    std::uint64_t h = 1469598103934665603ULL;
    for (auto b : payload) {
        h = (h ^ b) * 1099511628211ULL;
    }
    return static_cast<std::size_t>(h ^ (h >> 32));
}

} // namespace

Relay::Relay(EventLoop& loop, std::unique_ptr<UdpSender> sender, Resolver resolver, const Clock& clock,
             const Translator* translator)
    : loop_(loop), sender_(std::move(sender)), resolver_(std::move(resolver)), clock_(clock), translator_(translator),
      forward_buckets_(10, 20), shared_(std::make_shared<Shared>())
{
    shared_->loop = &loop_;
}

Relay::~Relay()
{
    std::lock_guard lock(shared_->mutex);
    shared_->loop = nullptr;
}

void Relay::configure(const ServiceConfig& config, ReceiverContext&)
{
    config_ = config;
    forward_buckets_.configure(config_.forward_rate, config_.forward_burst);
}

bool Relay::is_own_address(const IpAddress& ip, const ReceiverContext& context) const
{
    for (const auto& nic : context.interfaces()) {
        for (const auto& a : nic.addresses) {
            if (a.address == ip) {
                return true;
            }
        }
    }
    return false;
}

bool Relay::is_protected(const Mac& mac) const
{
    const bool listed = std::find(config_.protect.begin(), config_.protect.end(), mac) != config_.protect.end();
    return (config_.protect_mode == ProtectMode::include && listed) ||
           (config_.protect_mode == ProtectMode::exclude && !listed);
}

bool Relay::is_duplicate(const std::vector<std::uint8_t>& payload)
{
    if (config_.dedup_window == 0) {
        return false;
    }
    const auto now = clock_.steady();
    const auto window = std::chrono::seconds(config_.dedup_window);
    const auto h = payload_hash(payload);
    const auto it = recent_.find(h);
    if (it != recent_.end() && now - it->second < window) {
        return true;
    }
    if (it == recent_.end()) {
        if (recent_order_.size() >= dedup_capacity) {
            recent_.erase(recent_order_.front());
            recent_order_.pop_front();
        }
        recent_order_.push_back(h);
    }
    recent_[h] = now;
    return false;
}

void Relay::handle(const Datagram& d, const PacketParse& parse, Event event, ReceiverContext& context)
{
    auto& log = context.log();
    const auto discard = [&log](Event e, std::string_view reason) {
        e.name = "discarded";
        e.level = discard_level(reason);
        e.add("reason", std::string(reason));
        log.write(e);
    };
    if (sender_->is_own_port(d.source_port) && is_own_address(d.source, context)) {
        discard(event, "loop");
        return;
    }
    const Mac& mac = parse.packet->mac;
    const auto* per_mac = config_.find_mac(mac);
    const std::vector<ForwardEntry>* targets = nullptr;
    if (per_mac != nullptr && per_mac->forward) {
        targets = &*per_mac->forward;
    } else if (config_.forward_unknown || per_mac != nullptr) {
        targets = &config_.forward;
    }
    if (targets == nullptr || targets->empty()) {
        discard(event, "unknown_target");
        return;
    }

    bool verified = false;
    Action action = Action::start;
    if (is_protected(mac)) {
        if (!parse.valid()) {
            discard(event, parse.reason);
            return;
        }
        const auto r = context.check(d, *parse.packet, format_mac(mac), event);
        if (!r) {
            return;
        }
        verified = true;
        action = r->action;
    }

    const auto now = clock_.steady();
    auto& bucket = forward_buckets_.bucket(d.source, now);
    if (!bucket.take(now)) {
        if (const auto count = bucket.note_drop(now)) {
            Event e{"rate_limited", Level::warn, {}};
            e.add("src", format_ip(d.source)).add("dropped", std::to_string(*count));
            log.write(e);
        }
        return;
    }
    if (is_duplicate(d.payload)) {
        discard(event, "duplicate");
        return;
    }

    std::vector<std::uint8_t> payload = d.payload;
    const bool strip =
        per_mac != nullptr && per_mac->strip_password ? *per_mac->strip_password : config_.strip_password;
    if (strip && verified && action == Action::start && payload.size() == packet_size_password) {
        payload.resize(packet_size_plain);
    }
    std::vector<std::string> names;
    for (const auto& t : *targets) {
        names.push_back(t.text);
    }
    event.name = "forwarded";
    event.level = Level::info;
    event.add("to", join(names, ";"))
        .add("size", std::to_string(payload.size()))
        .add("verified", verified ? "yes" : "no");
    log.write(event);
    for (const auto& t : *targets) {
        send_to(t, payload, event, log);
    }
}

void Relay::send_to(const ForwardEntry& target, std::vector<std::uint8_t> payload, Event event, Logger& log)
{
    if (target.destination.ip) {
        send_now(*target.destination.ip, target, payload, event, log);
        return;
    }
    // Name resolution blocks, so it runs in a worker thread (RL-1).
    std::thread([shared = shared_, resolver = resolver_, target, payload = std::move(payload), event, &log,
                 this]() mutable {
        auto ip = resolver(target.destination.host);
        std::lock_guard lock(shared->mutex);
        if (shared->loop == nullptr) {
            return;
        }
        shared->loop->post([this, ip, target, payload, event, &log] {
            if (!ip) {
                Event e = event;
                e.name = "forward_failed";
                e.level = Level::error;
                e.add("target", target.text).add("error", render(translator_, ip.error()));
                log.write(e);
                return;
            }
            send_now(*ip, target, payload, event, log);
        });
    }).detach();
}

void Relay::send_now(const IpAddress& ip, const ForwardEntry& target, const std::vector<std::uint8_t>& payload,
                     Event event, Logger& log)
{
    auto st = sender_->send(ip, *target.destination.port, payload, target.iface);
    if (!st) {
        event.name = "forward_failed";
        event.level = Level::error;
        event.add("target", target.text).add("error", render(translator_, st.error()));
        log.write(event);
    }
}

} // namespace wolng
