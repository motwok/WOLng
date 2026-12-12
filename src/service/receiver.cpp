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

#include "service/receiver.hpp"

#include "core/message.hpp"
#include "core/text.hpp"
#include "version.hpp"

#include <algorithm>

namespace wolng {

namespace {

std::string family_name(Family f)
{
    return f == Family::v4 ? "IPv4" : "IPv6";
}

bool same_keys(const KeyMap& a, const KeyMap& b)
{
    if (a.size() != b.size()) {
        return false;
    }
    for (const auto& [id, entry] : a) {
        const auto it = b.find(id);
        if (it == b.end() || !(it->second.secret == entry.secret) || it->second.comment != entry.comment) {
            return false;
        }
    }
    return true;
}

} // namespace

std::string endpoint_text(const IpAddress& ip, std::uint16_t port)
{
    const auto text = format_ip(ip);
    return ip.family == Family::v4 ? text + ":" + std::to_string(port) : "[" + text + "]:" + std::to_string(port);
}

Event packet_event(std::string name, const Datagram& d)
{
    Event e{std::move(name), Level::info, {}};
    e.add("src", endpoint_text(d.source, d.source_port));
    return e;
}

Receiver::Receiver(ReceiverDeps deps) : deps_(std::move(deps)), failures_(10.0 / 60.0, 10)
{
    listener_ = deps_.make_listener([this](const Datagram& d) { handle(d); });
    std::vector<std::unique_ptr<Module>> modules;
    for (const auto& make : deps_.modules) {
        modules.push_back(make(*this));
    }
    router_ = std::make_unique<ModuleRouter>(*this, std::move(modules), deps_.profiles);
    router_->set_member_check([this](const Packet& packet, const VerifyResult& origin, const std::string& id,
                                     Event& event) { return check_member(packet, origin, id, event); });
}

Receiver::~Receiver()
{
    if (reload_timer_) {
        deps_.loop->cancel_timer(*reload_timer_);
    }
}

Expected<Receiver::Loaded> Receiver::load()
{
    auto trust = deps_.store->check_trust();
    if (!trust) {
        Event e{"not_trusted", Level::error, {}};
        e.add("error", render(deps_.translator, trust.error()));
        deps_.log->write(e);
        return trust.error();
    }
    std::vector<Error> errors;
    Loaded loaded;
    auto config = deps_.store->read_config();
    auto targets = deps_.store->read_targets();
    auto keys = deps_.store->read_keys();
    auto secrets = deps_.store->read_secrets();
    for (auto* r : {&config, &targets, &keys, &secrets}) {
        if (!*r) {
            errors.push_back(r->error());
        } else {
            errors.insert(errors.end(), (*r)->errors.begin(), (*r)->errors.end());
        }
    }
    if (errors.empty()) {
        auto c = load_config(config->document, router_->names());
        auto t = load_targets(targets->document);
        auto k = load_keys(keys->document);
        auto s = load_secrets(secrets->document);
        for (auto* list : {&c.errors, &t.errors, &k.errors, &s.errors}) {
            errors.insert(errors.end(), list->begin(), list->end());
        }
        if (errors.empty()) {
            for (const auto& name : c.unused) {
                Event e{"section_unused", Level::warn, {}};
                e.add("section", name);
                deps_.log->write(e);
            }
        }
        loaded = Loaded{std::move(c.config), std::move(t.targets), std::move(k.keys), std::move(s.secrets)};
    }
    for (auto* r : {&keys, &secrets}) {
        if (*r) {
            wipe((*r)->document);
        }
    }
    if (!errors.empty()) {
        for (const auto& error : errors) {
            Event e{"config_invalid", Level::error, {}};
            e.add("error", render(deps_.translator, error));
            deps_.log->write(e);
        }
        return errors.front();
    }
    return loaded;
}

void Receiver::apply(Loaded loaded)
{
    config_ = std::move(loaded.config);
    targets_ = std::move(loaded.targets);
    keys_ = std::move(loaded.keys);
    secrets_ = std::move(loaded.secrets);
    deps_.log->set_level(level_override_.value_or(config_.log_level));
    const double per_ip = config_.max_failures_per_minute;
    const double total = config_.max_failures_total_per_minute;
    failures_.configure(per_ip / 60.0, per_ip);
    if (global_failures_) {
        global_failures_->configure(total / 60.0, total);
    } else {
        global_failures_.emplace(total / 60.0, total, deps_.clock->steady());
    }
    router_->configure(config_);
}

Status Receiver::start(std::optional<Level> level)
{
    level_override_ = level;
    auto loaded = load();
    if (!loaded) {
        return loaded.error();
    }
    apply(std::move(*loaded));
    auto interfaces = deps_.network->interfaces();
    if (interfaces) {
        interfaces_ = std::move(*interfaces);
    }
    update_sockets(true);
    if (endpoints().empty()) {
        return make_error("err_no_socket");
    }
    auto watch = deps_.store->watch(*deps_.loop, [this] { schedule_reload(); });
    if (!watch) {
        return watch.error();
    }
    auto net = deps_.network->start(*deps_.loop, [this] { network_changed(); });
    if (!net) {
        Event e{"listen_failed", Level::error, {}};
        e.add("error", render(deps_.translator, net.error()));
        deps_.log->write(e);
    }
    replay_.start(deps_.clock->steady(), deps_.startup_window.value_or(code_lifetime(config_.totp_window)));
    running_ = true;
    Event e{"started", Level::info, {}};
    e.add("version", version_string).add("config", deps_.store->describe()).add("endpoints", join(endpoints(), ","));
    deps_.log->write(e);
    return ok_status();
}

void Receiver::network_changed()
{
    if (!config_.rebind) {
        return;
    }
    auto list = deps_.network->interfaces();
    if (list) {
        interfaces_ = std::move(*list);
    }
    update_sockets(false);
    Event e{"listen_changed", Level::info, {}};
    e.add("endpoints", join(endpoints(), ","));
    deps_.log->write(e);
}

void Receiver::stop()
{
    if (!running_) {
        return;
    }
    running_ = false;
    deps_.network->stop();
    router_->stop();
    for (const auto& entry : config_.listen) {
        for (auto family : {Family::v4, Family::v6}) {
            listener_->close(entry.port, family);
        }
    }
    deps_.log->write(Event{"stopped", Level::info, {}});
}

void Receiver::schedule_reload()
{
    if (reload_timer_) {
        deps_.loop->cancel_timer(*reload_timer_);
    }
    reload_timer_ = deps_.loop->add_timer(std::chrono::seconds(1), [this] {
        reload_timer_.reset();
        reload();
    });
}

void Receiver::reload()
{
    auto loaded = load();
    if (!loaded) {
        return;
    }
    auto sections = changed_sections(config_, loaded->config, router_->names());
    if (!(targets_ == loaded->targets)) {
        sections.push_back("targets");
    }
    if (!same_keys(keys_, loaded->keys)) {
        sections.push_back("keys");
    }
    const auto old_listen = config_.listen;
    apply(std::move(*loaded));
    for (const auto& entry : old_listen) {
        for (auto family : {Family::v4, Family::v6}) {
            listener_->close(entry.port, family);
        }
    }
    failed_.clear();
    update_sockets(true);
    Event e{"config_reloaded", Level::info, {}};
    e.add("sections", sections.empty() ? "-" : join(sections, ","));
    deps_.log->write(e);
}

void Receiver::update_sockets(bool log_failures)
{
    std::set<std::pair<std::uint16_t, Family>> wanted;
    for (const auto& entry : config_.listen) {
        const auto& b = entry.binding;
        if (b.kind == Binding::Kind::address) {
            wanted.insert({entry.port, b.address.family});
        } else if (b.kind == Binding::Kind::network) {
            wanted.insert({entry.port, b.network.network.family});
        } else {
            wanted.insert({entry.port, Family::v4});
            wanted.insert({entry.port, Family::v6});
        }
    }
    for (const auto& [port, family] : wanted) {
        if (listener_->is_open(port, family)) {
            continue;
        }
        auto st = listener_->open(port, family);
        if (st) {
            failed_.erase({port, family});
            continue;
        }
        if (log_failures || failed_.count({port, family}) == 0) {
            Event e{"listen_failed", Level::error, {}};
            e.add("port", std::to_string(port))
                .add("family", family_name(family))
                .add("error", render(deps_.translator, st.error()));
            deps_.log->write(e);
        }
        failed_.insert({port, family});
    }
}

std::vector<std::string> Receiver::endpoints() const
{
    std::vector<std::string> out;
    std::set<std::pair<std::uint16_t, Family>> seen;
    for (const auto& entry : config_.listen) {
        for (auto family : {Family::v4, Family::v6}) {
            if (listener_->is_open(entry.port, family) && seen.insert({entry.port, family}).second) {
                out.push_back(std::to_string(entry.port) + "/" + family_name(family));
            }
        }
    }
    return out;
}

bool Receiver::on_interface(std::uint32_t index, const IpAddress& address) const
{
    for (const auto& nic : interfaces_) {
        if (nic.index != index) {
            continue;
        }
        for (const auto& a : nic.addresses) {
            if (a.address == address) {
                return true;
            }
        }
    }
    return false;
}

bool Receiver::is_broadcast_on(const Datagram& d) const
{
    if (d.destination.family != Family::v4) {
        return false;
    }
    if (is_limited_broadcast(d.destination)) {
        return true;
    }
    for (const auto& nic : interfaces_) {
        if (nic.index != d.interface_index) {
            continue;
        }
        for (const auto& a : nic.addresses) {
            if (a.address.family == Family::v4 && a.prefix < 31 &&
                directed_broadcast(a.address, a.prefix) == d.destination) {
                return true;
            }
        }
    }
    return false;
}

bool Receiver::accepted(const Datagram& d) const
{
    const bool broadcast = is_broadcast_on(d);
    for (const auto& entry : config_.listen) {
        if (entry.port != d.local_port) {
            continue;
        }
        const auto& b = entry.binding;
        switch (b.kind) {
        case Binding::Kind::none:
            return true;
        case Binding::Kind::address:
            if (b.address == d.destination || (broadcast && on_interface(d.interface_index, b.address))) {
                return true;
            }
            break;
        case Binding::Kind::interface_index:
            if (b.index == d.interface_index) {
                return true;
            }
            break;
        case Binding::Kind::interface_name:
            for (const auto& nic : interfaces_) {
                if (nic.index == d.interface_index && (nic.name == b.name || nic.alias == b.name)) {
                    return true;
                }
            }
            break;
        case Binding::Kind::network:
            if (b.network.contains(d.destination)) {
                return true;
            }
            if (broadcast) {
                for (const auto& nic : interfaces_) {
                    for (const auto& a : nic.addresses) {
                        if (nic.index == d.interface_index && b.network.contains(a.address)) {
                            return true;
                        }
                    }
                }
            }
            break;
        }
    }
    return false;
}

void Receiver::log_discard(Event event, std::string_view reason)
{
    event.name = "discarded";
    event.level = discard_level(reason);
    event.add("reason", std::string(reason));
    deps_.log->write(event);
}

void Receiver::handle(const Datagram& d)
{
    if (!accepted(d)) {
        return;
    }
    Event event = packet_event("discarded", d);
    const auto parse = parse_packet(d.payload);
    if (!parse.packet) {
        log_discard(event, parse.reason);
        return;
    }
    event.add("mac", format_mac(parse.packet->mac));
    router_->handle(d, parse, std::move(event));
}

void Receiver::receive(const Datagram& d)
{
    Event event = packet_event("discarded", d);
    const auto parse = parse_packet(d.payload);
    if (!parse.packet) {
        log_discard(event, parse.reason);
        return;
    }
    event.add("mac", format_mac(parse.packet->mac));
    router_->receive(d, parse, std::move(event));
}

std::optional<VerifyResult> Receiver::check_member(const Packet& packet, const VerifyResult& origin,
                                                   const std::string& target_id, Event& event)
{
    event.add("target", target_id);
    const auto grant = targets_.find(target_id);
    const bool granted = grant != targets_.end();
    if (packet.password) {
        event.add("keyid", std::to_string(packet.password->keyid));
        if (!granted || !grant->second.allows(packet.password->keyid)) {
            log_discard(event, "key_not_granted");
            return std::nullopt;
        }
        const auto now = deps_.clock->steady();
        if (replay_.seen(packet, now)) {
            log_discard(event, "replayed");
            return std::nullopt;
        }
        replay_.remember(packet, now, config_.totp_window);
    } else if (!granted || !grant->second.start_without_totp) {
        log_discard(event, "totp_required");
        return std::nullopt;
    }
    event.add("action", std::string(action_name(origin.action)));
    return origin;
}

std::optional<VerifyResult> Receiver::check(const Datagram& d, const Packet& packet, const std::string& target_id,
                                            Event& event)
{
    event.add("target", target_id);
    const auto now = deps_.clock->steady();
    TokenBucket* per_ip = nullptr;
    if (packet.password) {
        event.add("keyid", std::to_string(packet.password->keyid));
        per_ip = &failures_.bucket(d.source, now);
        const bool ip_ok = per_ip->has_token(now);
        if (!ip_ok || !global_failures_->has_token(now)) {
            auto& bucket = ip_ok ? *global_failures_ : *per_ip;
            if (const auto count = bucket.note_drop(now)) {
                Event e{"rate_limited", Level::warn, {}};
                e.add("src", ip_ok ? std::string("*") : format_ip(d.source)).add("dropped", std::to_string(*count));
                deps_.log->write(e);
            }
            return std::nullopt;
        }
    }
    if (packet.password && replay_.starting(now)) {
        log_discard(event, "startup_window");
        return std::nullopt;
    }
    const auto grant = targets_.find(target_id);
    VerifyResult r;
    try {
        r = verify_packet(packet, grant == targets_.end() ? nullptr : &grant->second, keys_, config_.totp_window,
                          deps_.clock->unix_time(), *deps_.hmac,
                          [this, &packet, now] { return replay_.seen(packet, now); });
    } catch (const CryptoError& e) {
        Event failed = event;
        failed.name = "action_failed";
        failed.level = Level::error;
        failed.add("error", e.what());
        deps_.log->write(failed);
        return std::nullopt;
    }
    if (r.failure) {
        per_ip->consume(now);
        global_failures_->consume(now);
    }
    if (r.kind == VerifyResult::Kind::discarded) {
        log_discard(event, r.reason);
        return std::nullopt;
    }
    if (r.kind == VerifyResult::Kind::ambiguous) {
        Event e = event;
        e.name = "ambiguous";
        e.level = Level::warn;
        deps_.log->write(e);
        return std::nullopt;
    }
    event.add("action", std::string(action_name(r.action)));
    if (r.with_totp) {
        replay_.remember(packet, now, config_.totp_window);
        Event e = event;
        e.name = "verified";
        e.level = Level::debug;
        e.add("offset", std::to_string(r.step_offset));
        deps_.log->write(e);
    }
    return r;
}

std::optional<Secret> Receiver::secret(std::string_view name)
{
    const auto it = secrets_.find(name);
    if (it == secrets_.end()) {
        return std::nullopt;
    }
    return it->second;
}

} // namespace wolng
