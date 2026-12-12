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

#include "sdk/module.hpp"

#include <cstddef>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace wolng {

// Packets kept while modules reload for an unknown MAC (MOD-3); more are passed on as if the module said no.
constexpr std::size_t max_deferred = 64;
// Injected packets that inject again (MOD-7, MOD-8).
constexpr int max_inject_depth = 8;

// CHK-4 and CHK-8 of an injected packet for a target (MOD-7); nullopt: discarded and logged.
using MemberCheck = std::function<std::optional<VerifyResult>(const Packet& packet, const VerifyResult& origin,
                                                              const std::string& target_id, Event& event)>;

// Profiles of the command module are instances created per configuration (MOD-1).
using ProfileModuleFactory = std::function<std::unique_ptr<Module>(ModuleHost& host, const Profile& profile)>;

struct ModuleSet {
    std::vector<ModuleFactory> modules;
    ProfileModuleFactory profiles; // the command module
};

// Assignment of MACs to modules by priority (MOD-2, MOD-3), checks, delays and one queue per target
// (spec 10, MACH-4).
class ModuleRouter {
public:
    ModuleRouter(ModuleHost& host, std::vector<std::unique_ptr<Module>> modules, ProfileModuleFactory profiles);
    ~ModuleRouter();

    // Names of the loaded modules, with command if profiles are possible (MOD-6).
    const ModuleNames& names() const { return names_; }
    void configure(const ServiceConfig& config);
    void handle(const Datagram& d, const PacketParse& parse, Event event);
    // MOD-8
    void receive(const Datagram& d, const PacketParse& parse, Event event);
    // MOD-7
    void inject(const std::vector<std::string>& targets, const Injection& injection);
    void set_member_check(MemberCheck check) { member_check_ = std::move(check); }
    // A module's targets changed (ModuleHost::changed).
    void changed() { conflicts_.clear(); }
    void stop();

    std::size_t pending_count() const { return pending_.size(); }
    std::size_t deferred_count() const { return deferred_; }
    // Modules and profile instances in the order they are asked.
    std::vector<std::pair<std::string, std::uint32_t>> order() const;

private:
    struct Entry {
        std::shared_ptr<Module> module;
        std::uint32_t priority = 0;
        bool profile = false;
    };
    struct Job {
        std::shared_ptr<Module> module;
        Target target;
        Mac mac{};
        Request request;
        Event event;
        std::int64_t due = 0;
    };
    struct Pending {
        Job job;
        EventLoop::TimerId timer = 0;
    };
    struct Queue {
        std::deque<Job> jobs;
        bool busy = false;
    };
    struct Asking {
        Datagram datagram;
        PacketParse parse;
        Event event;
        std::size_t next = 0;
        std::optional<VerifyResult> checked; // injected (MOD-7)
        int depth = 0;
    };
    // Sets the injection depth for a call and restores it.
    class Depth {
    public:
        Depth(int& current, int value) : current_(current), saved_(current) { current_ = value; }
        ~Depth() { current_ = saved_; }
        Depth(const Depth&) = delete;
        Depth& operator=(const Depth&) = delete;

    private:
        int& current_;
        int saved_;
    };

    void route(std::shared_ptr<Asking> a);
    void ask(std::shared_ptr<Asking> a);
    void deliver(const std::shared_ptr<Module>& module, const Claim& claim, const Asking& a);
    Asking injected(const Injection& in, const Mac& mac, int depth) const;
    void resolved(const std::vector<std::string>& names, const Injection& in, int depth,
                  const std::vector<std::pair<std::shared_ptr<Module>, Target>>& targets);
    void dispatch(Job job, bool with_totp);
    void discard(Event event, std::string_view reason);
    void drop_pending(const std::string& id, const Event& event);
    void enqueue(Job job);
    void run_next(const std::string& id);
    void finished(const Job& job, const Outcome& outcome);

    ModuleHost& host_;
    std::vector<std::shared_ptr<Module>> fixed_;
    ProfileModuleFactory profiles_;
    ModuleNames names_;
    ServiceConfig config_;
    std::vector<std::pair<Profile, std::shared_ptr<Module>>> profile_modules_;
    std::vector<Entry> ordered_;
    std::set<std::pair<Mac, std::vector<std::string>>> conflicts_;
    std::map<std::string, Pending> pending_;
    std::map<std::string, Queue> queues_;
    std::size_t deferred_ = 0;
    MemberCheck member_check_;
    int depth_ = 0;
    std::uint64_t generation_ = 0;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

} // namespace wolng
