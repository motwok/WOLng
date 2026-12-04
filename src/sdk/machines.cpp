// SPDX-License-Identifier: AGPL-3.0-or-later
#include "sdk/machines.hpp"

#include "core/text.hpp"

#include <algorithm>
#include <set>

namespace wolng {

bool allowed_when(bool running, Action action)
{
    return action == Action::start ? !running : running;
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

std::shared_ptr<MachinePlatform> native_platform(std::string name, const std::optional<bool>& enabled,
                                                 std::uint32_t timeout, std::shared_ptr<NativeBackend> backend,
                                                 ModuleHost& host)
{
    return std::make_shared<NativePlatform>(std::move(name), enabled.value_or(false), std::chrono::seconds(timeout),
                                            std::move(backend), host.loop(), host.worker());
}

MachineModule::MachineModule(std::string name, ModuleHost& host, Factory factory, Signature signature)
    : name_(std::move(name)), host_(host), factory_(std::move(factory)), signature_(std::move(signature))
{
}

MachineModule::~MachineModule()
{
    *alive_ = false;
}

void MachineModule::configure(const ServiceConfig& config)
{
    ttl_ = std::chrono::minutes(config.cache_ttl);
    auto signature = signature_(config);
    if (configured_ == signature) {
        return;
    }
    configured_ = std::move(signature);
    ++generation_;
    platform_ = factory_(config);
    machines_.clear();
    loaded_ = false;
    loading_ = false;
    asked_at_.reset();
    host_.changed();
    if (platform_) {
        load();
    } else {
        auto waiting = std::move(waiting_);
        waiting_.clear();
        for (auto& [mac, done] : waiting) {
            done(std::nullopt);
        }
        auto listing = std::move(listing_);
        listing_.clear();
        for (auto& done : listing) {
            done(std::vector<Target>{});
        }
    }
}

void MachineModule::load()
{
    loading_ = true;
    platform_->load([this, alive = alive_, generation = generation_](Expected<std::vector<Machine>> result) {
        if (*alive && generation == generation_) {
            loaded(std::move(result));
        }
    });
}

void MachineModule::loaded(Expected<std::vector<Machine>> result)
{
    loading_ = false;
    loaded_ = true;
    loaded_at_ = host_.clock().steady();
    auto& log = host_.log();
    auto listing = std::move(listing_);
    listing_.clear();
    for (auto& done : listing) {
        if (result) {
            std::vector<Target> out;
            for (const auto& m : *result) {
                out.push_back(target_of(m));
            }
            done(std::move(out));
        } else {
            done(result.error());
        }
    }
    if (!result) {
        machines_.clear();
        Event e{"platform_unavailable", platform_->named() ? Level::warn : Level::info, {}};
        e.add("platform", platform_->name()).add("error", render(host_.translator(), result.error()));
        log.write(e);
    } else {
        machines_ = std::move(*result);
        std::size_t macs = 0;
        for (const auto& m : machines_) {
            macs += m.macs.size();
        }
        Event e{"cache_loaded", Level::debug, {}};
        e.add("platform", platform_->name())
            .add("machines", std::to_string(machines_.size()))
            .add("macs", std::to_string(macs));
        log.write(e);
        // Several machines of this module with one MAC: the first wins (MOD-3).
        std::map<Mac, std::vector<std::string>> owners;
        for (const auto& m : machines_) {
            for (const auto& mac : std::set<Mac>(m.macs.begin(), m.macs.end())) {
                owners[mac].push_back(platform_->name() + ":" + m.id);
            }
        }
        for (const auto& [mac, ids] : owners) {
            if (ids.size() > 1) {
                Event c{"mac_conflict", Level::warn, {}};
                c.add("mac", format_mac(mac)).add("targets", join(ids, ","));
                log.write(c);
            }
        }
    }
    host_.changed();
    auto waiting = std::move(waiting_);
    waiting_.clear();
    for (auto& [mac, done] : waiting) {
        done(find(mac));
    }
}

Target MachineModule::target_of(const Machine& machine) const
{
    return Target{platform_->name() + ":" + machine.id, machine.name, machine.macs};
}

Machine MachineModule::machine_of(const Target& target) const
{
    return Machine{target.id.substr(platform_->name().size() + 1), target.name, target.macs};
}

std::optional<Claim> MachineModule::find(const Mac& mac) const
{
    for (const auto& m : machines_) {
        if (std::find(m.macs.begin(), m.macs.end(), mac) != m.macs.end()) {
            return Claim{target_of(m), false};
        }
    }
    return std::nullopt;
}

std::optional<Claim> MachineModule::claims(const Mac& mac)
{
    if (platform_ && loaded_ && !loading_ && host_.clock().steady() - loaded_at_ >= ttl_) {
        load();
    }
    return find(mac);
}

void MachineModule::ask(const Mac& mac, std::function<void(std::optional<Claim>)> done)
{
    if (!platform_) {
        done(std::nullopt);
        return;
    }
    const auto now = host_.clock().steady();
    if (!loading_ && (!asked_at_ || now - *asked_at_ >= std::chrono::seconds(10))) {
        asked_at_ = now;
        load();
    }
    if (loading_) {
        waiting_.emplace_back(mac, std::move(done));
        return;
    }
    done(find(mac));
}

bool MachineModule::supports(const Target&, Action action, bool) const
{
    return platform_ && platform_->supports(action);
}

void MachineModule::perform(const Target& target, const Mac& mac, const Request& request,
                            std::function<void(Outcome)> done)
{
    platform_->perform(machine_of(target), mac, request.action, std::move(done));
}

void MachineModule::list(std::function<void(Expected<std::vector<Target>>)> done)
{
    if (!platform_) {
        done(std::vector<Target>{});
        return;
    }
    // A load that is running is fresh enough.
    listing_.push_back(std::move(done));
    if (!loading_) {
        load();
    }
}

void MachineModule::state(const Target& target, std::function<void(Expected<std::string>)> done)
{
    platform_->state(machine_of(target), std::move(done));
}

void MachineModule::stop()
{
    *alive_ = false;
}

} // namespace wolng
