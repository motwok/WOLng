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

// Interface between wolngd and its modules (E-88, MOD-1 - MOD-5).

#include "core/config.hpp"
#include "core/secret.hpp"
#include "core/verify.hpp"
#include "platform/platform.hpp"
#include "version.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace wolng {

// Changes with every incompatible change of this header.
inline constexpr std::uint32_t module_abi = 2;

// A VM, container, stack, the host or a relayed MAC.
struct Target {
    std::string id; // full target id (TGT-2)
    std::string name;
    std::vector<Mac> macs;

    bool operator==(const Target&) const = default;
};

// The answer to "is this your MAC?".
struct Claim {
    Target target;
    // The module gets the raw packet in handle() and checks it itself (MOD-4).
    bool raw = false;
};

// TGT-3: input names the target by name, id, id without its platform, <platform>:<name|id> or one of its MACs.
bool names_target(const Target& target, std::string_view input);

// A packet that a raw module checked, passed on to other targets (MOD-7).
struct Injection {
    Datagram datagram;   // as received
    Packet packet;       // as received
    VerifyResult result; // the check of the injecting target
    std::string via;     // its target id
};

struct Request {
    Action action = Action::start;
    bool with_totp = false;
    std::chrono::seconds delay{0}; // own_delay modules only (WAIT-4)
    IpAddress source;
};

struct Outcome {
    enum class Kind : std::uint8_t { executed, unchanged, failed, canceled };
    Kind kind = Kind::executed;
    std::string state;          // unchanged: the state that rules the action out
    std::optional<Error> error; // failed
    std::string reason;         // failed: timeout, no_shutdown_component, ...
    std::string out;            // command output (BM-5)
    std::string err;

    static Outcome unchanged(std::string state);
    static Outcome failed(Error error, std::string reason = {});
    static Outcome canceled();
};

// Runs a job on another thread (MACH-7).
class Worker {
public:
    virtual ~Worker() = default;
    virtual void start(std::function<void()> job) = 0;
};

// One detached thread per job.
Worker& thread_worker();

// What the core offers a module. Every call on the loop thread.
class ModuleHost {
public:
    virtual ~ModuleHost() = default;
    virtual Logger& log() = 0;
    virtual EventLoop& loop() = 0;
    virtual const Clock& clock() = 0;
    virtual const Translator* translator() = 0;
    virtual ProcessRunner& runner() = 0;
    virtual Worker& worker() = 0;
    // A secret of the store (KEY-6).
    virtual std::optional<Secret> secret(std::string_view name) = 0;
    // For raw claims: CHK-3 .. CHK-8 against a target id; nullopt: discarded and logged.
    virtual std::optional<VerifyResult> check(const Datagram& d, const Packet& packet, const std::string& target_id,
                                              Event& event) = 0;
    virtual const std::vector<NetInterface>& interfaces() const = 0;
    // The targets of a module changed: conflicts are logged again (MOD-3).
    virtual void changed() = 0;
    // Passes a checked packet on to targets given as in TGT-3 (MOD-7).
    virtual void inject(const std::vector<std::string>& targets, const Injection& injection) = 0;
    // Handles a datagram as if received (MOD-8).
    virtual void receive(const Datagram& d) = 0;
};

class Module {
public:
    virtual ~Module() = default;
    // Module name; for a profile of the command module the profile name.
    virtual const std::string& name() const = 0;
    // The OS keeps the delay (WAIT-4): the core passes it to perform() instead of waiting.
    virtual bool own_delay() const { return false; }

    // The configuration was loaded or reloaded; checked by the core before.
    virtual void configure(const ServiceConfig& config) = 0;

    // From the current cache, without waiting.
    virtual std::optional<Claim> claims(const Mac& mac) = 0;
    // The MAC is unknown to all modules: may reload (MACH-2), then answers on the loop thread.
    virtual void ask(const Mac& mac, std::function<void(std::optional<Claim>)> done) = 0;

    // CHK-7
    virtual bool supports(const Target& target, Action action, bool with_totp) const = 0;
    // State check and execution (BM-4, DK-5).
    virtual void perform(const Target& target, const Mac& mac, const Request& request,
                         std::function<void(Outcome)> done) = 0;
    // A raw claim; parse.packet is set.
    virtual void handle(const Datagram& d, const PacketParse& parse, Event event);

    // Targets for target scan and the management commands (TGT-3); an error: the module is unavailable.
    virtual void list(std::function<void(Expected<std::vector<Target>>)> done) = 0;
    virtual void state(const Target& target, std::function<void(Expected<std::string>)> done) = 0;

    // The service ends (WAIT-3); late callbacks must not run after this.
    virtual void stop() {}
};

using ModuleFactory = std::function<std::unique_ptr<Module>(ModuleHost& host)>;

// What wolng_module_entry, the only exported symbol of a module binary, returns (LOAD-3).
struct ModuleEntry {
    std::uint32_t abi;
    const char* release; // must equal the release of wolngd
    const char* name;
    std::unique_ptr<Module> (*create)(ModuleHost& host);
};

} // namespace wolng

#if defined(_WIN32)
#define WOLNG_MODULE_EXPORT __declspec(dllexport)
#else
#define WOLNG_MODULE_EXPORT __attribute__((visibility("default")))
#endif

// Defines the entry of a module binary.
#define WOLNG_MODULE(module_name, factory)                                                                             \
    extern "C" WOLNG_MODULE_EXPORT const ::wolng::ModuleEntry* wolng_module_entry()                                    \
    {                                                                                                                  \
        static const ::wolng::ModuleEntry entry{::wolng::module_abi, ::wolng::version_string, module_name, factory};   \
        return &entry;                                                                                                 \
    }
