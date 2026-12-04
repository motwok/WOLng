// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "core/config.hpp"
#include "core/keys.hpp"
#include "core/packet.hpp"
#include "core/rate_limit.hpp"
#include "core/replay.hpp"
#include "core/verify.hpp"
#include "platform/platform.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace wolng {

// What extensions (relay, machines) can use from the receiver.
class ReceiverContext {
public:
    virtual ~ReceiverContext() = default;
    // CHK-3 .. CHK-6 against a target id; logs discards. nullopt: discarded.
    virtual std::optional<VerifyResult> check(const Datagram& d, const Packet& packet, const std::string& target_id,
                                              Event& event) = 0;
    virtual Logger& log() = 0;
    virtual EventLoop& loop() = 0;
    virtual const std::vector<NetInterface>& interfaces() const = 0;
    virtual const ServiceConfig& config() const = 0;
    virtual const std::set<Mac>& host_macs() const = 0;
};

class ReceiverExtension {
public:
    virtual ~ReceiverExtension() = default;
    virtual void configure(const ServiceConfig& config, ReceiverContext& context) = 0;
    // A packet whose MAC is not a host MAC (or the host function is off); parse.packet is set.
    virtual void handle(const Datagram& d, const PacketParse& parse, Event event, ReceiverContext& context) = 0;
    // MACs that belong to targets of the extension (MACH-3).
    virtual bool claims(const Mac& mac) const = 0;
    // The service ends (WAIT-3).
    virtual void stop() {}
};

struct ReceiverDeps {
    ProgramKind kind = ProgramKind::hostd;
    Logger* log = nullptr;
    const Clock* clock = nullptr;
    EventLoop* loop = nullptr;
    NetworkMonitor* network = nullptr;
    ServiceStore* store = nullptr;
    HostControl* host = nullptr;
    const HmacSha1* hmac = nullptr;
    const Translator* translator = nullptr;
    std::function<std::unique_ptr<UdpListener>(std::function<void(const Datagram&)>)> make_listener;
    ReceiverExtension* extension = nullptr;
    // Replaces (2w+1)*30 s after the start (CHK-8.3); tests only.
    std::optional<std::chrono::seconds> startup_window;
};

// Common service core of W1 - W4: sockets, packet checks, host function, reload (spec 5, 9, 10, 11).
class Receiver final : public ReceiverContext {
public:
    explicit Receiver(ReceiverDeps deps);
    ~Receiver() override;

    // Loads the store and binds; an error ends the service (exit 1). level overrides log_level (run).
    Status start(std::optional<Level> level = std::nullopt);
    void stop();
    // Reload after 1 s of quiet (CFG-6).
    void schedule_reload();
    void reload();
    void handle(const Datagram& d);

    std::optional<VerifyResult> check(const Datagram& d, const Packet& packet, const std::string& target_id,
                                      Event& event) override;
    Logger& log() override { return *deps_.log; }
    EventLoop& loop() override { return *deps_.loop; }
    const std::vector<NetInterface>& interfaces() const override { return interfaces_; }
    const ServiceConfig& config() const override { return config_; }

    const std::set<Mac>& host_macs() const override { return host_macs_; }
    std::vector<std::string> endpoints() const;

private:
    struct Loaded {
        ServiceConfig config;
        TargetMap targets;
        KeyMap keys;
    };

    Expected<Loaded> load();
    void apply(Loaded loaded);
    void network_changed();
    void refresh_network();
    void update_sockets(bool log_failures);
    bool accepted(const Datagram& d) const;
    bool on_interface(std::uint32_t index, const IpAddress& address) const;
    bool is_broadcast_on(const Datagram& d) const;
    void handle_host(const Datagram& d, const Packet& packet, Event event);
    void execute_host(Action action, const Datagram& d, Event event);
    void log_discard(Event event, std::string_view reason);

    ReceiverDeps deps_;
    std::unique_ptr<UdpListener> listener_;
    ServiceConfig config_;
    TargetMap targets_;
    KeyMap keys_;
    std::optional<Level> level_override_;
    std::vector<NetInterface> interfaces_;
    std::set<Mac> host_macs_;
    std::set<std::pair<std::uint16_t, Family>> failed_;
    KeyedBuckets failures_;
    std::optional<TokenBucket> global_failures_;
    ReplayGuard replay_;
    std::optional<EventLoop::TimerId> reload_timer_;
    bool running_ = false;
};

// Base event of a datagram: src=<ip>:<port>.
Event packet_event(std::string name, const Datagram& d);
std::string endpoint_text(const IpAddress& ip, std::uint16_t port);

} // namespace wolng
