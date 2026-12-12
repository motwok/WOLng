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

#include "service/router.hpp"

#include "core/text.hpp"

#include <algorithm>

namespace wolng {

ModuleRouter::ModuleRouter(ModuleHost& host, std::vector<std::unique_ptr<Module>> modules,
                           ProfileModuleFactory profiles)
    : host_(host), profiles_(std::move(profiles))
{
    for (auto& m : modules) {
        names_.insert(m->name());
        fixed_.push_back(std::move(m));
    }
    std::sort(fixed_.begin(), fixed_.end(), [](const auto& a, const auto& b) { return a->name() < b->name(); });
    if (profiles_) {
        names_.insert("command");
    }
}

ModuleRouter::~ModuleRouter()
{
    *alive_ = false;
    for (const auto& [id, p] : pending_) {
        host_.loop().cancel_timer(p.timer);
    }
}

void ModuleRouter::configure(const ServiceConfig& config)
{
    config_ = config;
    ++generation_;
    deferred_ = 0;
    conflicts_.clear();
    std::vector<std::pair<Profile, std::shared_ptr<Module>>> profile_modules;
    if (profiles_) {
        for (const auto& p : config.profiles) {
            const auto old = std::find_if(profile_modules_.begin(), profile_modules_.end(),
                                          [&p](const auto& e) { return e.first == p; });
            profile_modules.emplace_back(p, old != profile_modules_.end() ? old->second : profiles_(host_, p));
        }
    }
    for (auto& [p, m] : profile_modules_) {
        const bool kept = std::any_of(profile_modules.begin(), profile_modules.end(),
                                      [&m = m](const auto& e) { return e.second == m; });
        if (!kept) {
            m->stop();
        }
    }
    profile_modules_ = std::move(profile_modules);

    ordered_.clear();
    for (const auto& m : fixed_) {
        ordered_.push_back(Entry{m, config.priority_of(m->name()), false});
    }
    for (const auto& [p, m] : profile_modules_) {
        ordered_.push_back(Entry{m, config.profile_priority(p.name), true});
    }
    std::stable_sort(ordered_.begin(), ordered_.end(),
                     [](const Entry& a, const Entry& b) { return a.priority > b.priority; });
    for (const auto& e : ordered_) {
        e.module->configure(config);
    }
}

std::vector<std::pair<std::string, std::uint32_t>> ModuleRouter::order() const
{
    std::vector<std::pair<std::string, std::uint32_t>> out;
    for (const auto& e : ordered_) {
        out.emplace_back(e.module->name(), e.priority);
    }
    return out;
}

void ModuleRouter::discard(Event event, std::string_view reason)
{
    event.name = "discarded";
    event.level = discard_level(reason);
    event.add("reason", std::string(reason));
    host_.log().write(event);
}

void ModuleRouter::handle(const Datagram& d, const PacketParse& parse, Event event)
{
    const Mac mac = parse.packet->mac;
    std::vector<std::pair<std::shared_ptr<Module>, Claim>> found;
    for (const auto& e : ordered_) {
        if (auto c = e.module->claims(mac)) {
            found.emplace_back(e.module, std::move(*c));
        }
    }
    if (found.empty()) {
        ask(std::make_shared<Asking>(Asking{d, parse, std::move(event), 0}));
        return;
    }
    if (found.size() > 1) {
        std::vector<std::string> ids;
        for (const auto& [m, c] : found) {
            ids.push_back(c.target.id);
        }
        if (conflicts_.insert({mac, ids}).second) {
            Event e{"mac_conflict", Level::warn, {}};
            e.add("mac", format_mac(mac)).add("targets", join(ids, ","));
            host_.log().write(e);
        }
    }
    deliver(found.front().first, found.front().second, d, parse, std::move(event));
}

void ModuleRouter::ask(std::shared_ptr<Asking> a)
{
    struct Answer {
        bool sync = true;
        bool answered = false;
        bool ignored = false;
        std::optional<Claim> claim;
    };
    const Mac mac = a->parse.packet->mac;
    while (a->next < ordered_.size()) {
        auto module = ordered_[a->next++].module;
        auto answer = std::make_shared<Answer>();
        module->ask(mac,
                    [this, alive = alive_, generation = generation_, a, answer, module](std::optional<Claim> claim) {
                        if (answer->sync) {
                            answer->answered = true;
                            answer->claim = std::move(claim);
                            return;
                        }
                        if (!*alive || answer->ignored || generation != generation_) {
                            return;
                        }
                        --deferred_;
                        if (claim) {
                            deliver(module, *claim, a->datagram, a->parse, std::move(a->event));
                        } else {
                            ask(a);
                        }
                    });
        answer->sync = false;
        if (answer->answered) {
            if (answer->claim) {
                deliver(module, *answer->claim, a->datagram, a->parse, std::move(a->event));
                return;
            }
            continue;
        }
        if (deferred_ < max_deferred) {
            ++deferred_;
            return;
        }
        answer->ignored = true;
    }
    discard(std::move(a->event), a->parse.reason.empty() ? "unknown_target" : a->parse.reason);
}

void ModuleRouter::deliver(const std::shared_ptr<Module>& module, const Claim& claim, const Datagram& d,
                           const PacketParse& parse, Event event)
{
    if (claim.raw) {
        module->handle(d, parse, std::move(event));
        return;
    }
    if (!parse.reason.empty()) {
        event.add("target", claim.target.id);
        discard(std::move(event), parse.reason);
        return;
    }
    const auto r = host_.check(d, *parse.packet, claim.target.id, event);
    if (!r) {
        return;
    }
    event.add("name", claim.target.name);
    Request request;
    request.action = r->action;
    request.with_totp = r->with_totp;
    request.source = d.source;
    dispatch(Job{module, claim.target, parse.packet->mac, request, std::move(event), 0}, r->with_totp);
}

void ModuleRouter::drop_pending(const std::string& id, const Event& event)
{
    const auto it = pending_.find(id);
    if (it == pending_.end()) {
        return;
    }
    host_.loop().cancel_timer(it->second.timer);
    Event e = event;
    e.name = "pending_canceled";
    e.add("canceled", std::string(action_name(it->second.job.request.action)));
    host_.log().write(e);
    pending_.erase(it);
}

void ModuleRouter::dispatch(Job job, bool with_totp)
{
    const auto action = job.request.action;
    if (!job.module->supports(job.target, action, with_totp)) {
        discard(std::move(job.event), "action_not_supported");
        return;
    }
    const bool delayed = action == Action::shutdown || action == Action::restart;
    std::uint32_t delay = 0;
    if (delayed) {
        const bool own = job.module->own_delay();
        const auto* overrides = config_.find_mac(job.mac);
        if (action == Action::shutdown) {
            delay = own ? config_.host_shutdown_delay : config_.machine_shutdown_delay;
        } else {
            delay = own ? config_.host_restart_delay : config_.machine_restart_delay;
        }
        if (overrides != nullptr) {
            delay = (action == Action::shutdown ? overrides->shutdown_delay : overrides->restart_delay).value_or(delay);
        }
    }
    if (job.module->own_delay()) {
        // The OS keeps the delay and the scheduled shutdown (WAIT-4, HOST-2).
        job.request.delay = std::chrono::seconds(delay);
        job.due = host_.clock().unix_time() + delay;
        enqueue(std::move(job));
        return;
    }
    const auto id = job.target.id;
    const bool has_pending = pending_.count(id) != 0;
    if (action == Action::start && !with_totp && has_pending) {
        job.event.name = "state_unchanged";
        job.event.add("state", "pending");
        host_.log().write(job.event);
        return;
    }
    if (!delayed) {
        drop_pending(id, job.event);
        enqueue(std::move(job));
        return;
    }
    if (has_pending) {
        host_.loop().cancel_timer(pending_[id].timer);
        pending_.erase(id);
    }
    if (delay == 0) {
        enqueue(std::move(job));
        return;
    }
    Event e = job.event;
    e.name = "pending_scheduled";
    e.add("delay", std::to_string(delay)).add("due", format_utc(host_.clock().unix_time() + delay));
    host_.log().write(e);
    // Canceled by stop() and the destructor.
    const auto timer = host_.loop().add_timer(std::chrono::seconds(delay), [this, id] {
        auto pending = std::move(pending_[id].job);
        pending_.erase(id);
        enqueue(std::move(pending));
    });
    pending_[id] = Pending{std::move(job), timer};
}

void ModuleRouter::enqueue(Job job)
{
    const auto id = job.target.id;
    auto& q = queues_[id];
    q.jobs.push_back(std::move(job));
    if (!q.busy) {
        run_next(id);
    }
}

void ModuleRouter::run_next(const std::string& id)
{
    auto& q = queues_[id];
    if (q.jobs.empty()) {
        queues_.erase(id);
        return;
    }
    q.busy = true;
    auto job = std::move(q.jobs.front());
    q.jobs.pop_front();
    auto module = job.module;
    const auto target = job.target;
    const auto mac = job.mac;
    const auto request = job.request;
    module->perform(target, mac, request, [this, alive = alive_, job = std::move(job)](Outcome outcome) {
        if (!*alive) {
            return;
        }
        finished(job, outcome);
        queues_[job.target.id].busy = false;
        run_next(job.target.id);
    });
}

void ModuleRouter::finished(const Job& job, const Outcome& outcome)
{
    Event e = job.event;
    auto& log = host_.log();
    switch (outcome.kind) {
    case Outcome::Kind::executed:
        if (job.request.delay.count() > 0) {
            e.name = "pending_scheduled";
            e.add("delay", std::to_string(job.request.delay.count())).add("due", format_utc(job.due));
            log.write(e);
            return;
        }
        e.name = "executed";
        log.write(e);
        if (!outcome.out.empty() || !outcome.err.empty()) {
            Event out{"command_output", Level::debug, {}};
            out.add("target", job.target.id).add("out", outcome.out).add("err", outcome.err);
            log.write(out);
        }
        return;
    case Outcome::Kind::unchanged:
        e.name = "state_unchanged";
        if (!outcome.state.empty()) {
            e.add("state", outcome.state);
        }
        log.write(e);
        return;
    case Outcome::Kind::canceled:
        e.name = "pending_canceled";
        log.write(e);
        return;
    case Outcome::Kind::failed:
        break;
    }
    e.name = "action_failed";
    e.level = Level::error;
    e.add("error", render(host_.translator(), *outcome.error));
    if (!outcome.reason.empty()) {
        e.add("reason", outcome.reason);
    }
    if (!outcome.out.empty() || !outcome.err.empty()) {
        e.add("out", outcome.out).add("err", outcome.err);
    }
    log.write(e);
}

void ModuleRouter::stop()
{
    for (auto& [id, p] : pending_) {
        host_.loop().cancel_timer(p.timer);
        Event e = p.job.event;
        e.name = "pending_dropped";
        e.level = Level::warn;
        host_.log().write(e);
    }
    pending_.clear();
    *alive_ = false;
    for (const auto& e : ordered_) {
        e.module->stop();
    }
}

} // namespace wolng
