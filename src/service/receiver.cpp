// SPDX-License-Identifier: AGPL-3.0-or-later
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
    for (auto* r : {&config, &targets, &keys}) {
        if (!*r) {
            errors.push_back(r->error());
        } else {
            errors.insert(errors.end(), (*r)->errors.begin(), (*r)->errors.end());
        }
    }
    if (errors.empty()) {
        auto c = load_config(config->document, deps_.kind);
        auto t = load_targets(targets->document);
        auto k = load_keys(keys->document);
        wipe(keys->document);
        for (auto* list : {&c.errors, &t.errors, &k.errors}) {
            errors.insert(errors.end(), list->begin(), list->end());
        }
        loaded = Loaded{std::move(c.config), std::move(t.targets), std::move(k.keys)};
    }
    if (keys) {
        wipe(keys->document);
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
    deps_.log->set_level(level_override_.value_or(config_.log_level));
    const double per_ip = config_.max_failures_per_minute;
    const double total = config_.max_failures_total_per_minute;
    failures_.configure(per_ip / 60.0, per_ip);
    if (global_failures_) {
        global_failures_->configure(total / 60.0, total);
    } else {
        global_failures_.emplace(total / 60.0, total, deps_.clock->steady());
    }
    if (deps_.extension != nullptr) {
        deps_.extension->configure(config_, *this);
    }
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
    refresh_network();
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
    refresh_network();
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
    if (deps_.extension != nullptr) {
        deps_.extension->stop();
    }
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
    auto sections = changed_sections(config_, loaded->config, deps_.kind);
    if (!(targets_ == loaded->targets)) {
        sections.push_back("targets");
    }
    if (!same_keys(keys_, loaded->keys)) {
        sections.push_back("keys");
    }
    const auto old_listen = config_.listen;
    apply(std::move(*loaded));
    refresh_network();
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

void Receiver::refresh_network()
{
    host_macs_.clear();
    if (!config_.host_macs.empty()) {
        host_macs_.insert(config_.host_macs.begin(), config_.host_macs.end());
        return;
    }
    for (const auto& nic : interfaces_) {
        if (!nic.loopback && nic.mac && is_usable_mac(*nic.mac)) {
            host_macs_.insert(*nic.mac);
        }
    }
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
    const Mac& mac = parse.packet->mac;
    event.add("mac", format_mac(mac));
    if (config_.host_enabled && host_macs_.count(mac) != 0) {
        if (!parse.reason.empty()) {
            log_discard(event, parse.reason);
            return;
        }
        if (deps_.extension != nullptr && deps_.extension->claims(mac)) {
            log_discard(event, "ambiguous_target");
            return;
        }
        handle_host(d, *parse.packet, event);
        return;
    }
    if (deps_.extension != nullptr) {
        deps_.extension->handle(d, parse, event, *this);
        return;
    }
    log_discard(event, parse.reason.empty() ? "unknown_target" : parse.reason);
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

void Receiver::handle_host(const Datagram& d, const Packet& packet, Event event)
{
    const auto r = check(d, packet, "host", event);
    if (!r) {
        return;
    }
    const bool supported = r->action == Action::shutdown || r->action == Action::restart ||
                           r->action == Action::shutdown_now || (r->action == Action::start && r->with_totp);
    if (!supported) {
        log_discard(event, "action_not_supported");
        return;
    }
    execute_host(r->action, d, event);
}

void Receiver::execute_host(Action action, const Datagram& d, Event event)
{
    auto& log = *deps_.log;
    const auto* translator = deps_.translator;
    const auto failed = [&log, translator](Event e, const Error& error) {
        e.name = "action_failed";
        e.level = Level::error;
        e.add("error", render(translator, error));
        log.write(e);
    };
    if (action == Action::start) {
        deps_.host->cancel([&log, failed, event](Expected<bool> r) mutable {
            if (!r) {
                failed(event, r.error());
                return;
            }
            event.name = *r ? "pending_canceled" : "state_unchanged";
            log.write(event);
        });
        return;
    }
    const auto* overrides = config_.find_mac(*parse_mac(*event.find("mac")));
    std::uint32_t delay = 0;
    if (action == Action::shutdown) {
        delay = overrides != nullptr && overrides->shutdown_delay ? *overrides->shutdown_delay
                                                                  : config_.host_shutdown_delay;
    } else if (action == Action::restart) {
        delay =
            overrides != nullptr && overrides->restart_delay ? *overrides->restart_delay : config_.host_restart_delay;
    }
    const auto os_action = action == Action::restart ? Action::restart : Action::shutdown;
    const auto message =
        render(deps_.translator, os_action == Action::restart ? "msg_host_restart" : "msg_host_shutdown",
               {format_ip(d.source)});
    const auto due = deps_.clock->unix_time() + delay;
    deps_.host->schedule(os_action, delay, message, [&log, failed, event, delay, due](Status st) mutable {
        if (!st) {
            failed(event, st.error());
            return;
        }
        if (delay > 0) {
            event.name = "pending_scheduled";
            event.add("delay", std::to_string(delay)).add("due", format_utc(due));
        } else {
            event.name = "executed";
        }
        log.write(event);
    });
}

} // namespace wolng
