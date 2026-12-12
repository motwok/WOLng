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

#include "core/config.hpp"
#include "core/keys.hpp"
#include "core/packet.hpp"
#include "core/rate_limit.hpp"
#include "core/replay.hpp"
#include "core/verify.hpp"
#include "platform/platform.hpp"
#include "sdk/module.hpp"
#include "service/router.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace wolng {

struct ReceiverDeps {
    Logger* log = nullptr;
    const Clock* clock = nullptr;
    EventLoop* loop = nullptr;
    NetworkMonitor* network = nullptr;
    ServiceStore* store = nullptr;
    const HmacSha1* hmac = nullptr;
    const Translator* translator = nullptr;
    ProcessRunner* runner = nullptr;
    Worker* worker = nullptr;
    std::function<std::unique_ptr<UdpListener>(std::function<void(const Datagram&)>)> make_listener;
    std::vector<ModuleFactory> modules;
    ProfileModuleFactory profiles;
    // Replaces (2w+1)*30 s after the start (CHK-8.3); tests only.
    std::optional<std::chrono::seconds> startup_window;
};

// The service core of wolngd: sockets, packet checks, reload and the modules (spec 5, 9, 11a).
class Receiver final : public ModuleHost {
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
    const Clock& clock() override { return *deps_.clock; }
    const Translator* translator() override { return deps_.translator; }
    ProcessRunner& runner() override { return *deps_.runner; }
    Worker& worker() override { return *deps_.worker; }
    std::optional<Secret> secret(std::string_view name) override;
    const std::vector<NetInterface>& interfaces() const override { return interfaces_; }
    void changed() override { router_->changed(); }
    void inject(const std::vector<std::string>& targets, const Injection& injection) override
    {
        router_->inject(targets, injection);
    }
    void receive(const Datagram& d) override;
    // MOD-7.3
    std::optional<VerifyResult> check_member(const Packet& packet, const VerifyResult& origin,
                                             const std::string& target_id, Event& event);

    const ServiceConfig& config() const { return config_; }
    const ModuleRouter& router() const { return *router_; }
    std::vector<std::string> endpoints() const;

private:
    struct Loaded {
        ServiceConfig config;
        TargetMap targets;
        KeyMap keys;
        SecretMap secrets;
    };

    Expected<Loaded> load();
    void apply(Loaded loaded);
    void network_changed();
    void update_sockets(bool log_failures);
    bool accepted(const Datagram& d) const;
    bool on_interface(std::uint32_t index, const IpAddress& address) const;
    bool is_broadcast_on(const Datagram& d) const;
    void log_discard(Event event, std::string_view reason);

    ReceiverDeps deps_;
    std::unique_ptr<UdpListener> listener_;
    std::unique_ptr<ModuleRouter> router_;
    ServiceConfig config_;
    TargetMap targets_;
    KeyMap keys_;
    SecretMap secrets_;
    std::optional<Level> level_override_;
    std::vector<NetInterface> interfaces_;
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
