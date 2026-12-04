// SPDX-License-Identifier: AGPL-3.0-or-later
#include "machines/machines.hpp"

#include "core/text.hpp"

#include <algorithm>
#include <set>
#include <thread>

namespace wolng {

Outcome Outcome::unchanged(std::string state)
{
    Outcome o;
    o.kind = Kind::unchanged;
    o.state = std::move(state);
    return o;
}

Outcome Outcome::failed(Error error, std::string reason)
{
    Outcome o;
    o.kind = Kind::failed;
    o.error = std::move(error);
    o.reason = std::move(reason);
    return o;
}

bool allowed_when(bool running, Action action)
{
    return action == Action::start ? !running : running;
}

namespace {

class ThreadWorker final : public Worker {
public:
    void start(std::function<void()> job) override { std::thread(std::move(job)).detach(); }
};

} // namespace

Worker& thread_worker()
{
    static ThreadWorker worker;
    return worker;
}

NativePlatform::NativePlatform(std::string name, bool named, std::chrono::seconds timeout,
                               std::shared_ptr<NativeBackend> backend, EventLoop& loop, Worker& worker)
    : name_(std::move(name)), named_(named), timeout_(timeout), backend_(std::move(backend)), loop_(loop),
      worker_(worker), link_(std::make_shared<Link>())
{
    link_->loop = &loop_;
}

NativePlatform::~NativePlatform()
{
    std::lock_guard lock(link_->mutex);
    link_->loop = nullptr;
}

Error NativePlatform::timeout_error() const
{
    return make_error("err_platform_timeout", {name_, std::to_string(timeout_.count())});
}

template <class R>
void NativePlatform::call(std::function<R(NativeBackend&)> work, std::function<void(R)> done, R on_timeout)
{
    struct Call {
        std::function<void(R)> done;
        bool finished = false;
        EventLoop::TimerId timer = 0;
    };
    auto c = std::make_shared<Call>();
    c->done = std::move(done);
    c->timer = loop_.add_timer(timeout_, [c, on_timeout = std::move(on_timeout)]() mutable {
        if (!c->finished) {
            c->finished = true;
            c->done(std::move(on_timeout));
        }
    });
    worker_.start([c, work = std::move(work), backend = backend_, link = link_]() mutable {
        auto result = work(*backend);
        std::lock_guard lock(link->mutex);
        if (link->loop == nullptr) {
            return;
        }
        link->loop->post([c, link, result = std::move(result)]() mutable {
            // Runs on the loop thread, where the platform is destroyed: no lock needed.
            if (c->finished || link->loop == nullptr) {
                return;
            }
            c->finished = true;
            link->loop->cancel_timer(c->timer);
            c->done(std::move(result));
        });
    });
}

void NativePlatform::load(std::function<void(Expected<std::vector<Machine>>)> done)
{
    call<Expected<std::vector<Machine>>>([](NativeBackend& b) { return b.list(); }, std::move(done), timeout_error());
}

void NativePlatform::perform(const Machine& machine, const Mac&, Action action, std::function<void(Outcome)> done)
{
    call<Outcome>([machine, action](NativeBackend& b) { return b.perform(machine, action); }, std::move(done),
                  Outcome::failed(timeout_error(), "timeout"));
}

void NativePlatform::state(const Machine& machine, std::function<void(Expected<std::string>)> done)
{
    call<Expected<std::string>>([machine](NativeBackend& b) { return b.state(machine); }, std::move(done),
                                timeout_error());
}

std::string platform_signature(const ServiceConfig& c)
{
    const auto flag = [](const std::optional<bool>& v) { return v ? (*v ? "1" : "0") : "-"; };
    std::string s = std::string(flag(c.hyperv_enabled)) + "|" + std::to_string(c.hyperv_timeout) + "|" +
                    flag(c.libvirt_enabled) + "|" + c.libvirt_uri + "|" + std::to_string(c.libvirt_timeout) + "|" +
                    flag(c.docker_enabled) + "|" + c.docker_socket + "|" + std::to_string(c.docker_timeout);
    for (const auto& p : c.profiles) {
        s += "\n" + p.name + "|" + p.list + "|" + p.status + "|" + p.start + "|" + p.shutdown + "|" + p.shutdown_now +
             "|" + p.stop + "|" + p.reset + "|" + p.restart + "|" + join(p.running_states, ",") + "|" +
             std::to_string(p.timeout) + "|" + p.run_as;
    }
    return s;
}

MachineService::MachineService(EventLoop& loop, Logger& log, const Clock& clock, const Translator* translator,
                               PlatformFactory factory, std::unique_ptr<ReceiverExtension> relay)
    : loop_(loop), log_(log), clock_(clock), translator_(translator), factory_(std::move(factory)),
      relay_(std::move(relay))
{
}

MachineService::~MachineService()
{
    *alive_ = false;
    for (const auto& [id, p] : pending_) {
        loop_.cancel_timer(p.timer);
    }
}

void MachineService::configure(const ServiceConfig& config, ReceiverContext& context)
{
    context_ = &context;
    config_ = config;
    if (relay_) {
        relay_->configure(config, context);
    }
    auto signature = platform_signature(config);
    if (configured_ && signature == signature_) {
        return;
    }
    signature_ = std::move(signature);
    configured_ = true;
    ++generation_;
    slots_.clear();
    for (auto& platform : factory_(config)) {
        slots_.push_back(Slot{std::move(platform), {}, false, false, {}, std::nullopt});
    }
    rebuild_index();
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        load(i);
    }
}

void MachineService::load(std::size_t slot)
{
    slots_[slot].loading = true;
    slots_[slot].platform->load(
        [this, alive = alive_, generation = generation_, slot](Expected<std::vector<Machine>> result) {
            if (*alive && generation == generation_) {
                loaded(slot, std::move(result));
            }
        });
}

bool MachineService::loading() const
{
    return std::any_of(slots_.begin(), slots_.end(), [](const Slot& s) { return s.loading; });
}

void MachineService::loaded(std::size_t index, Expected<std::vector<Machine>> result)
{
    auto& slot = slots_[index];
    slot.loading = false;
    slot.loaded = true;
    slot.loaded_at = clock_.steady();
    const auto& name = slot.platform->name();
    if (!result) {
        slot.machines.clear();
        Event e{"platform_unavailable", slot.platform->named() ? Level::warn : Level::info, {}};
        e.add("platform", name).add("error", render(translator_, result.error()));
        log_.write(e);
    } else {
        slot.machines = std::move(*result);
        std::size_t macs = 0;
        for (const auto& m : slot.machines) {
            macs += m.macs.size();
        }
        Event e{"cache_loaded", Level::debug, {}};
        e.add("platform", name).add("machines", std::to_string(slot.machines.size())).add("macs", std::to_string(macs));
        log_.write(e);
    }
    rebuild_index();
    log_conflicts(slot);
    if (!loading()) {
        auto deferred = std::move(deferred_);
        deferred_.clear();
        for (auto& p : deferred) {
            process(p.datagram, p.parse, std::move(p.event), true);
        }
    }
}

void MachineService::rebuild_index()
{
    index_.clear();
    for (const auto& slot : slots_) {
        for (const auto& m : slot.machines) {
            const auto id = slot.platform->name() + ":" + m.id;
            for (const auto& mac : m.macs) {
                auto& targets = index_[mac];
                if (std::none_of(targets.begin(), targets.end(), [&](const Target& t) { return t.id == id; })) {
                    targets.push_back(Target{id, m, slot.platform});
                }
            }
        }
    }
}

void MachineService::log_conflicts(const Slot& slot)
{
    std::set<Mac> seen;
    for (const auto& m : slot.machines) {
        for (const auto& mac : m.macs) {
            if (!seen.insert(mac).second) {
                continue;
            }
            const bool host = config_.host_enabled && context_->host_macs().count(mac) != 0;
            const auto* settings = config_.find_mac(mac);
            const bool forward = settings != nullptr && settings->forward;
            const auto& targets = index_[mac];
            if (!host && !forward && targets.size() < 2) {
                continue;
            }
            std::vector<std::string> ids;
            if (host) {
                ids.emplace_back("host");
            }
            for (const auto& t : targets) {
                ids.push_back(t.id);
            }
            if (forward) {
                ids.emplace_back("forward");
            }
            Event e{"mac_conflict", host ? Level::error : Level::warn, {}};
            e.add("mac", format_mac(mac)).add("targets", join(ids, ","));
            log_.write(e);
        }
    }
}

bool MachineService::claims(const Mac& mac) const
{
    return index_.count(mac) != 0;
}

void MachineService::discard(Event event, std::string_view reason)
{
    event.name = "discarded";
    event.level = discard_level(reason);
    event.add("reason", std::string(reason));
    log_.write(event);
}

void MachineService::unknown(const Datagram& d, const PacketParse& parse, Event event)
{
    if (relay_) {
        relay_->handle(d, parse, std::move(event), *context_);
        return;
    }
    discard(std::move(event), "unknown_target");
}

void MachineService::handle(const Datagram& d, const PacketParse& parse, Event event, ReceiverContext&)
{
    process(d, parse, std::move(event), false);
}

void MachineService::process(const Datagram& d, const PacketParse& parse, Event event, bool retry)
{
    const auto now = clock_.steady();
    const auto ttl = std::chrono::minutes(config_.cache_ttl);
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        if (slots_[i].loaded && !slots_[i].loading && now - slots_[i].loaded_at >= ttl) {
            load(i);
        }
    }
    const Mac mac = parse.packet->mac;
    const auto it = index_.find(mac);
    if (it == index_.end()) {
        if (!retry) {
            for (std::size_t i = 0; i < slots_.size(); ++i) {
                auto& slot = slots_[i];
                if (!slot.loading &&
                    (!slot.unknown_reload_at || now - *slot.unknown_reload_at >= std::chrono::seconds(10))) {
                    slot.unknown_reload_at = now;
                    load(i);
                }
            }
            if (loading() && deferred_.size() < max_deferred) {
                deferred_.push_back(Deferred{d, parse, std::move(event)});
                return;
            }
        }
        unknown(d, parse, std::move(event));
        return;
    }
    if (it->second.size() > 1) {
        discard(std::move(event), "ambiguous_target");
        return;
    }
    const Target target = it->second.front();
    if (!parse.reason.empty()) {
        event.add("target", target.id);
        discard(std::move(event), parse.reason);
        return;
    }
    const auto r = context_->check(d, *parse.packet, target.id, event);
    if (r) {
        dispatch(target, mac, *r, std::move(event));
    }
}

void MachineService::drop_pending(const std::string& id, const Event& event)
{
    const auto it = pending_.find(id);
    if (it == pending_.end()) {
        return;
    }
    loop_.cancel_timer(it->second.timer);
    Event e = event;
    e.name = "pending_canceled";
    e.add("canceled", std::string(action_name(it->second.job.action)));
    log_.write(e);
    pending_.erase(it);
}

void MachineService::dispatch(const Target& target, const Mac& mac, const VerifyResult& r, Event event)
{
    event.add("name", target.machine.name);
    if (!target.platform->supports(r.action)) {
        discard(std::move(event), "action_not_supported");
        return;
    }
    const bool has_pending = pending_.count(target.id) != 0;
    if (r.action == Action::start && !r.with_totp && has_pending) {
        event.name = "state_unchanged";
        event.add("state", "pending");
        log_.write(event);
        return;
    }
    if (r.action == Action::shutdown || r.action == Action::restart) {
        const auto* overrides = config_.find_mac(mac);
        std::uint32_t delay =
            r.action == Action::shutdown ? config_.machine_shutdown_delay : config_.machine_restart_delay;
        if (overrides != nullptr) {
            const auto& own = r.action == Action::shutdown ? overrides->shutdown_delay : overrides->restart_delay;
            delay = own.value_or(delay);
        }
        if (has_pending) {
            loop_.cancel_timer(pending_[target.id].timer);
            pending_.erase(target.id);
        }
        if (delay > 0) {
            Event e = event;
            e.name = "pending_scheduled";
            e.add("delay", std::to_string(delay)).add("due", format_utc(clock_.unix_time() + delay));
            log_.write(e);
            const auto id = target.id;
            // Canceled by stop() and the destructor.
            const auto timer = loop_.add_timer(std::chrono::seconds(delay), [this, id] {
                auto job = std::move(pending_[id].job);
                pending_.erase(id);
                enqueue(std::move(job));
            });
            pending_[id] = Pending{Job{target, mac, r.action, std::move(event)}, timer};
            return;
        }
    } else {
        drop_pending(target.id, event);
    }
    enqueue(Job{target, mac, r.action, std::move(event)});
}

void MachineService::enqueue(Job job)
{
    auto& q = queues_[job.target.id];
    const auto id = job.target.id;
    q.jobs.push_back(std::move(job));
    if (!q.busy) {
        run_next(id);
    }
}

void MachineService::run_next(const std::string& id)
{
    auto& q = queues_[id];
    if (q.jobs.empty()) {
        queues_.erase(id);
        return;
    }
    q.busy = true;
    auto job = std::move(q.jobs.front());
    q.jobs.pop_front();
    auto platform = job.target.platform;
    const auto machine = job.target.machine;
    const auto mac = job.mac;
    const auto action = job.action;
    platform->perform(machine, mac, action, [this, alive = alive_, job = std::move(job)](Outcome outcome) {
        if (!*alive) {
            return;
        }
        finished(job, outcome);
        queues_[job.target.id].busy = false;
        run_next(job.target.id);
    });
}

void MachineService::finished(const Job& job, const Outcome& outcome)
{
    Event e = job.event;
    if (outcome.kind == Outcome::Kind::executed) {
        e.name = "executed";
        log_.write(e);
        if (!outcome.out.empty() || !outcome.err.empty()) {
            Event out{"command_output", Level::debug, {}};
            out.add("target", job.target.id).add("out", outcome.out).add("err", outcome.err);
            log_.write(out);
        }
        return;
    }
    if (outcome.kind == Outcome::Kind::unchanged) {
        e.name = "state_unchanged";
        e.add("state", outcome.state);
        log_.write(e);
        return;
    }
    e.name = "action_failed";
    e.level = Level::error;
    e.add("error", render(translator_, *outcome.error));
    if (!outcome.reason.empty()) {
        e.add("reason", outcome.reason);
    }
    if (!outcome.out.empty() || !outcome.err.empty()) {
        e.add("out", outcome.out).add("err", outcome.err);
    }
    log_.write(e);
}

void MachineService::stop()
{
    for (auto& [id, p] : pending_) {
        loop_.cancel_timer(p.timer);
        Event e = p.job.event;
        e.name = "pending_dropped";
        e.level = Level::warn;
        log_.write(e);
    }
    pending_.clear();
    *alive_ = false;
    if (relay_) {
        relay_->stop();
    }
}

std::vector<MachineListing> list_machines(const PlatformList& platforms, EventLoop& loop, const Translator* translator)
{
    std::vector<MachineListing> out(platforms.size());
    std::size_t outstanding = platforms.size();
    const auto finish_one = [&outstanding, &loop] {
        if (--outstanding == 0) {
            loop.stop();
        }
    };
    for (std::size_t i = 0; i < platforms.size(); ++i) {
        auto platform = platforms[i];
        out[i].platform = platform->name();
        platform->load([&, i, platform](Expected<std::vector<Machine>> result) {
            if (!result) {
                out[i].error = result.error();
                finish_one();
                return;
            }
            for (std::size_t j = 0; j < result->size(); ++j) {
                out[i].machines.push_back({(*result)[j], std::string()});
                ++outstanding;
                platform->state((*result)[j], [&, i, j](Expected<std::string> state) {
                    out[i].machines[j].second = state ? *state : render(translator, state.error());
                    finish_one();
                });
            }
            finish_one();
        });
    }
    if (outstanding > 0) {
        loop.run();
    }
    return out;
}

} // namespace wolng
