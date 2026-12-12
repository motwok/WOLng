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

#include "core/profile.hpp"
#include "sdk/module.hpp"

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace wolng {

// Two-state check (BM-4, DK-5): start only when off, all other actions only when running.
bool allowed_when(bool running, Action action);

// Machines of one platform (MACH-1); the name is the prefix of the target ids. Callbacks on the loop thread.
class MachinePlatform {
public:
    virtual ~MachinePlatform() = default;
    virtual const std::string& name() const = 0;
    // Switched on explicitly or a profile: platform_unavailable at warn instead of info.
    virtual bool named() const = 0;
    // CHK-7; the machine as last loaded.
    virtual bool supports(const Machine& machine, Action action) const = 0;
    virtual void load(std::function<void(Expected<std::vector<Machine>>)> done) = 0;
    // State check and execution.
    virtual void perform(const Machine& machine, const Mac& mac, Action action, std::function<void(Outcome)> done) = 0;
    // Current state for target scan; "-" without a state query.
    virtual void state(const Machine& machine, std::function<void(Expected<std::string>)> done) = 0;
};

// Blocking calls of a native platform (Hyper-V, libvirt, Docker); may run on several threads at once.
class NativeBackend {
public:
    virtual ~NativeBackend() = default;
    virtual Expected<std::vector<Machine>> list() = 0;
    virtual Outcome perform(const Machine& machine, Action action) = 0;
    virtual Expected<std::string> state(const Machine& machine) = 0;
    // CHK-7; called on the loop thread. Default: everything but update (UPD-1).
    virtual bool supports(const Machine& machine, Action action) const;
};

// Native platform: every call in a worker, with a timeout on the loop (MACH-7). A call that runs
// into the timeout is not waited for; its late result is dropped.
class NativePlatform final : public MachinePlatform {
public:
    // update_timeout: for update (UPD-1), timeout for everything else (MACH-7).
    NativePlatform(std::string name, bool named, std::chrono::seconds timeout, std::chrono::seconds update_timeout,
                   std::shared_ptr<NativeBackend> backend, EventLoop& loop, Worker& worker);
    ~NativePlatform() override;

    const std::string& name() const override { return name_; }
    bool named() const override { return named_; }
    bool supports(const Machine& machine, Action action) const override;
    void load(std::function<void(Expected<std::vector<Machine>>)> done) override;
    void perform(const Machine& machine, const Mac& mac, Action action, std::function<void(Outcome)> done) override;
    void state(const Machine& machine, std::function<void(Expected<std::string>)> done) override;

private:
    struct Link {
        std::mutex mutex;
        EventLoop* loop = nullptr;
    };

    template <class R>
    void call(std::chrono::seconds timeout, std::function<R(NativeBackend&)> work, std::function<void(R)> done,
              R on_timeout);
    Error timeout_error(std::chrono::seconds timeout) const;

    std::string name_;
    bool named_;
    std::chrono::seconds timeout_;
    std::chrono::seconds update_timeout_;
    std::shared_ptr<NativeBackend> backend_;
    EventLoop& loop_;
    Worker& worker_;
    std::shared_ptr<Link> link_;
};

// Native platform with its timeouts; named = switched on explicitly (MACH-1). update_timeout 0: timeout.
std::shared_ptr<MachinePlatform> native_platform(std::string name, const std::optional<bool>& enabled,
                                                 std::uint32_t timeout, std::shared_ptr<NativeBackend> backend,
                                                 ModuleHost& host, std::uint32_t update_timeout = 0);

// A module whose targets are the machines of one platform, with the cache of MACH-2: loaded on
// configure, after cache_ttl on access and on ask() at most once per 10 s.
class MachineModule final : public Module {
public:
    // Builds the platform of a configuration; nullptr: switched off. Equal signatures keep the cache.
    using Factory = std::function<std::shared_ptr<MachinePlatform>(const ServiceConfig& config)>;
    using Signature = std::function<std::string(const ServiceConfig& config)>;

    MachineModule(std::string name, ModuleHost& host, Factory factory, Signature signature);
    ~MachineModule() override;

    const std::string& name() const override { return name_; }
    void configure(const ServiceConfig& config) override;
    std::optional<Claim> claims(const Mac& mac) override;
    void ask(const Mac& mac, std::function<void(std::optional<Claim>)> done) override;
    bool supports(const Target& target, Action action, bool with_totp) const override;
    void perform(const Target& target, const Mac& mac, const Request& request,
                 std::function<void(Outcome)> done) override;
    void list(std::function<void(Expected<std::vector<Target>>)> done) override;
    void state(const Target& target, std::function<void(Expected<std::string>)> done) override;
    void stop() override;

private:
    void load();
    void loaded(Expected<std::vector<Machine>> result);
    std::optional<Claim> find(const Mac& mac) const;
    Target target_of(const Machine& machine) const;
    Machine machine_of(const Target& target) const;

    std::string name_;
    ModuleHost& host_;
    Factory factory_;
    Signature signature_;
    std::optional<std::string> configured_;
    std::chrono::minutes ttl_{10};
    std::shared_ptr<MachinePlatform> platform_;
    std::vector<Machine> machines_;
    bool loaded_ = false;
    bool loading_ = false;
    SteadyTime loaded_at_{};
    std::optional<SteadyTime> asked_at_;
    std::vector<std::pair<Mac, std::function<void(std::optional<Claim>)>>> waiting_;
    std::vector<std::function<void(Expected<std::vector<Target>>)>> listing_;
    std::uint64_t generation_ = 0;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

} // namespace wolng
