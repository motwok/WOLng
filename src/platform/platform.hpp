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

// OS-neutral interfaces of the platform layer (BLD-5); the OS implementations live in
// platform/<os>, tests use fakes.

#include "core/config.hpp"
#include "core/expected.hpp"
#include "core/ini.hpp"
#include "core/keys.hpp"
#include "core/log.hpp"
#include "core/mac.hpp"
#include "core/message.hpp"
#include "core/net.hpp"
#include "core/otp.hpp"
#include "core/rate_limit.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace wolng {

class Clock {
public:
    virtual ~Clock() = default;
    virtual std::int64_t unix_time() const = 0;
    virtual SteadyTime steady() const = 0;
};

Clock& system_clock();

// Single-threaded event loop on IOCP / epoll / kqueue (NET-6); post() and stop() are thread-safe.
class EventLoop {
public:
    using TimerId = std::uint64_t;
    virtual ~EventLoop() = default;
    virtual void run() = 0;
    virtual void stop() = 0;
    virtual void post(std::function<void()> fn) = 0;
    // One-shot OS timer; the callback runs on the loop thread.
    virtual TimerId add_timer(std::chrono::milliseconds delay, std::function<void()> fn) = 0;
    virtual void cancel_timer(TimerId id) = 0;
};

std::unique_ptr<EventLoop> make_event_loop();

struct Datagram {
    std::vector<std::uint8_t> payload;
    IpAddress source;
    std::uint16_t source_port = 0;
    IpAddress destination;
    std::uint32_t interface_index = 0;
    std::uint16_t local_port = 0;
};

// Wildcard UDP sockets with packet info (NET-2); datagrams are delivered on the loop thread.
class UdpListener {
public:
    virtual ~UdpListener() = default;
    virtual Status open(std::uint16_t port, Family family) = 0;
    virtual void close(std::uint16_t port, Family family) = 0;
    virtual bool is_open(std::uint16_t port, Family family) const = 0;
};

std::unique_ptr<UdpListener> make_udp_listener(EventLoop& loop, std::function<void(const Datagram&)> on_datagram);

// Sends single datagrams from long-lived sockets on ephemeral ports (RL-9: own ports are known).
class UdpSender {
public:
    virtual ~UdpSender() = default;
    // iface: empty or a name/index for IP_BOUND_IF / SO_BINDTODEVICE / IP_UNICAST_IF.
    virtual Status send(const IpAddress& destination, std::uint16_t port, std::span<const std::uint8_t> payload,
                        const std::string& iface) = 0;
    virtual bool is_own_port(std::uint16_t port) const = 0;
};

std::unique_ptr<UdpSender> make_udp_sender();

// Name resolution, first address, IPv4 preferred (RL-1, SD-9); blocking.
Expected<IpAddress> resolve_host(const std::string& host);

struct InterfaceAddress {
    IpAddress address;
    std::uint8_t prefix = 0;
};

struct NetInterface {
    std::uint32_t index = 0;
    std::string name;  // Linux/macOS name, Windows alias (friendly name)
    std::string alias; // Windows adapter name, empty elsewhere
    std::optional<Mac> mac;
    bool loopback = false;
    std::vector<InterfaceAddress> addresses;
};

// Interface table and change notifications (NET-5).
class NetworkMonitor {
public:
    virtual ~NetworkMonitor() = default;
    virtual Expected<std::vector<NetInterface>> interfaces() = 0;
    // Calls on_change on the loop thread after iface or address changes.
    virtual Status start(EventLoop& loop, std::function<void()> on_change) = 0;
    virtual void stop() = 0;
};

std::unique_ptr<NetworkMonitor> make_network_monitor();

// Configuration, grants, keys and secrets of wolngd (CFG-1) with trust check (SEC-2) and change watch (CFG-6).
class ServiceStore {
public:
    virtual ~ServiceStore() = default;
    virtual std::string describe() const = 0;
    virtual Status check_trust() = 0;
    // Missing data reads as an empty document; syntax errors are in IniParse::errors.
    virtual Expected<IniParse> read_config() = 0;
    // key: the type; name: the key (differs for any_key sections).
    virtual Status set_config(const SectionInfo& section, const std::string& arg, const KeyInfo& key,
                              const std::string& name, const std::vector<std::string>& values) = 0;
    virtual Expected<IniParse> read_targets() = 0;
    virtual Status write_targets(const TargetMap& targets) = 0;
    // Secrets come back as Base32 values; callers wipe the document after parsing.
    virtual Expected<IniParse> read_keys() = 0;
    virtual Status write_keys(const KeyMap& keys) = 0;
    // Secrets of the modules (KEY-6); callers wipe the document after parsing.
    virtual Expected<IniParse> read_secrets() = 0;
    virtual Status write_secrets(const SecretMap& secrets) = 0;
    virtual Status watch(EventLoop& loop, std::function<void()> on_change) = 0;
};

// Overwrites all values of a document (SEC-3).
void wipe(IniDocument& document);

// Shutdown and restart of the host through the OS (HOST-3); results arrive on the loop thread.
class HostControl {
public:
    virtual ~HostControl() = default;
    // action: shutdown or restart
    virtual void schedule(Action action, std::uint32_t delay_seconds, const std::string& message,
                          std::function<void(Status)> done) = 0;
    // true: a scheduled shutdown was canceled; false: none was scheduled
    virtual void cancel(std::function<void(Expected<bool>)> done) = 0;
};

struct ProcessResult {
    int exit_code = -1;
    bool timed_out = false;
    std::string out;
    std::string err;
    std::optional<Error> start_error;
};

// Child processes without a shell (BM-5); the end is reported event-driven on the loop thread.
class ProcessRunner {
public:
    virtual ~ProcessRunner() = default;
    virtual void run(const std::vector<std::string>& argv, std::chrono::seconds timeout,
                     std::function<void(ProcessResult)> done) = 0;
    // With these variables ("NAME=value") added to or replacing those of the service (COMP-1).
    virtual void run_env(const std::vector<std::string>& argv, const std::vector<std::string>& env,
                         std::chrono::seconds timeout, std::function<void(ProcessResult)> done) = 0;
    // As user (UID, GID, supplementary groups, HOME); Linux/macOS only (BM-1).
    virtual void run_as(const std::string& user, const std::vector<std::string>& argv, std::chrono::seconds timeout,
                        std::function<void(ProcessResult)> done) = 0;
};

std::unique_ptr<ProcessRunner> make_process_runner(EventLoop& loop);

// The environment "current" with "extra" ("NAME=value") added; an extra variable replaces one of the same name
// (names without case on Windows).
std::vector<std::string> merge_environment(const std::vector<std::string>& current,
                                           const std::vector<std::string>& extra);

// Program store of the OS (CFG-1); config_file replaces the configuration file (run -config, Linux/macOS).
std::unique_ptr<ServiceStore> make_service_store(const std::string& config_file = {});

// Real host control, or in WOLNG_TEST_HOOKS builds one that only logs (TST-2).
std::unique_ptr<HostControl> make_host_control(EventLoop& loop, ProcessRunner& runner, Logger& log);

// Stop on Ctrl+C / SIGTERM / SIGINT, reload on SIGHUP (SVC-5).
Status install_stop_handlers(EventLoop& loop, std::function<void()> on_stop, std::function<void()> on_reload);

// Readiness and stop requests of the service manager (SVC-2 .. SVC-4).
class ServiceHost {
public:
    virtual ~ServiceHost() = default;
    virtual void ready() = 0;
    virtual void stopping() = 0;
    // Called from any thread when the service manager asks to stop.
    virtual void set_stop_handler(std::function<void()> on_stop) = 0;
};

// Windows: runs body inside the service control dispatcher (CLI-6); elsewhere directly.
int run_service(const std::function<int(ServiceHost&)>& body);

// "<time> <level> <event> key=value ..." on stderr (LOG-1, run).
std::unique_ptr<LogSink> make_console_sink();

// Event log / journald / unified log (LOG-1, service).
std::unique_ptr<LogSink> make_service_sink();

// Catalog of the user's (service: system's) language (L10N-2).
std::unique_ptr<Translator> make_translator();

// Administrator / root (CLI-4).
bool is_admin();

std::string host_name();

// Module binaries in their folder (LOAD-1, LOAD-2, LOAD-6).
class ModuleLoader {
public:
    using Entry = void (*)();
    virtual ~ModuleLoader() = default;
    virtual const std::string& directory() const = 0;
    // Owner and write access of the folder or a file (LOAD-2); a missing path is fine.
    virtual Status check_trust(const std::string& path) = 0;
    // Module files of the folder, sorted; none without the folder.
    virtual Expected<std::vector<std::string>> files() = 0;
    // wolng_module_entry of a file: err_module_load, err_module_entry. Loaded files stay loaded.
    virtual Expected<Entry> load(const std::string& path) = 0;
};

std::unique_ptr<ModuleLoader> make_module_loader();

} // namespace wolng
