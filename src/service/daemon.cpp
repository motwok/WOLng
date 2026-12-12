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

#include "service/daemon.hpp"

#include "platform/console.hpp"
#include "platform/crypto.hpp"
#include "service/module_loading.hpp"
#include "version.hpp"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <iterator>

namespace wolng {

namespace {

std::unique_ptr<UdpListener> listener(EventLoop& loop, std::function<void(const Datagram&)> fn,
                                      std::function<void()>& on_stop, std::function<void()>& on_reload)
{
#if defined(WOLNG_TEST_HOOKS)
    // Integration tests stop and reload the service with these datagrams.
    fn = [&on_stop, &on_reload, fn = std::move(fn)](const Datagram& d) {
        const std::string text(d.payload.begin(), d.payload.end());
        if (text == "WOLNG_TEST_STOP") {
            on_stop();
        } else if (text == "WOLNG_TEST_RELOAD") {
            on_reload();
        } else {
            fn(d);
        }
    };
#else
    (void)on_stop;
    (void)on_reload;
#endif
    return make_udp_listener(loop, std::move(fn));
}

class CliModuleHost final : public ModuleHost {
public:
    CliModuleHost(const Translator* translator, SecretMap secrets)
        : sink_(make_console_sink()), log_(*sink_, Level::error), loop_(make_event_loop()),
          runner_(make_process_runner(*loop_)), translator_(translator), secrets_(std::move(secrets))
    {
        if (auto list = make_network_monitor()->interfaces()) {
            interfaces_ = std::move(*list);
        }
    }

    Logger& log() override { return log_; }
    EventLoop& loop() override { return *loop_; }
    const Clock& clock() override { return system_clock(); }
    const Translator* translator() override { return translator_; }
    ProcessRunner& runner() override { return *runner_; }
    Worker& worker() override { return thread_worker(); }
    std::optional<Secret> secret(std::string_view name) override
    {
        const auto it = secrets_.find(name);
        return it == secrets_.end() ? std::nullopt : std::optional<Secret>(it->second);
    }
    std::optional<VerifyResult> check(const Datagram&, const Packet&, const std::string&, Event&) override
    {
        return std::nullopt;
    }
    const std::vector<NetInterface>& interfaces() const override { return interfaces_; }
    void changed() override {}
    void inject(const std::vector<std::string>&, const Injection&) override {}
    void receive(const Datagram&) override {}

private:
    std::unique_ptr<LogSink> sink_;
    Logger log_;
    std::unique_ptr<EventLoop> loop_;
    std::unique_ptr<ProcessRunner> runner_;
    const Translator* translator_;
    SecretMap secrets_;
    std::vector<NetInterface> interfaces_;
};

// The built-in modules and those of the module folder (LOAD-3); infos: every module with its state (CLI-7).
ModuleSet with_loaded(const ModuleSet& builtin, Logger& log, std::vector<ModuleInfo>* infos = nullptr)
{
    CliModuleHost host(nullptr, {});
    std::vector<std::string> names;
    for (const auto& make : builtin.modules) {
        names.push_back(make(host)->name());
    }
    names.emplace_back("command");
    const auto loaded = load_modules(*make_module_loader(), names, log);
    ModuleSet set = builtin;
    set.modules.insert(set.modules.end(), loaded.factories.begin(), loaded.factories.end());
    if (infos != nullptr) {
        for (const auto& name : names) {
            infos->push_back(ModuleInfo{name, std::string(version_string), std::nullopt});
        }
        infos->insert(infos->end(), loaded.infos.begin(), loaded.infos.end());
    }
    return set;
}

// Errors of loading modules on the console.
struct CliLog {
    std::unique_ptr<LogSink> sink = make_console_sink();
    Logger log{*sink, Level::error};
};

} // namespace

std::unique_ptr<ModuleHost> make_cli_module_host(const Translator* translator, SecretMap secrets)
{
    return std::make_unique<CliModuleHost>(translator, std::move(secrets));
}

int run_daemon(const RunOptions& options, bool service_mode, const ModuleSet& builtin)
{
    const auto body = [&](ServiceHost* service) -> int {
        auto sink = service_mode ? make_service_sink() : make_console_sink();
        Logger log(*sink, options.level.value_or(Level::info));
        const auto modules = with_loaded(builtin, log);
        auto loop = make_event_loop();
        auto runner = make_process_runner(*loop);
        auto store = make_service_store(options.config_file);
        auto network = make_network_monitor();
        auto translator = make_translator();

        ReceiverDeps deps;
        deps.log = &log;
        deps.clock = &system_clock();
        deps.loop = loop.get();
        deps.network = network.get();
        deps.store = store.get();
        deps.hmac = &system_hmac();
        deps.translator = translator.get();
        deps.runner = runner.get();
        deps.worker = &thread_worker();
        deps.modules = modules.modules;
        deps.profiles = modules.profiles;
#if defined(WOLNG_TEST_HOOKS)
        if (const char* s = std::getenv("WOLNG_TEST_STARTUP_WINDOW_S")) {
            deps.startup_window = std::chrono::seconds(std::atoi(s));
        }
#endif
        auto* loop_ptr = loop.get();
        // Stop requests may come from other threads (console, service manager): post to the loop.
        std::function<void()> on_stop = [loop_ptr] { loop_ptr->post([loop_ptr] { loop_ptr->stop(); }); };
        std::function<void()> on_reload;
        deps.make_listener = [&](std::function<void(const Datagram&)> fn) {
            return listener(*loop, std::move(fn), on_stop, on_reload);
        };
        Receiver receiver(deps);
        on_reload = [&receiver] { receiver.reload(); };

        auto handlers = install_stop_handlers(*loop, on_stop, on_reload);
        if (service != nullptr) {
            service->set_stop_handler(on_stop);
        }
        auto started = handlers ? receiver.start(options.level) : handlers;
        if (!started) {
            Event e{"stopped", Level::error, {}};
            e.add("error", render(translator.get(), started.error()));
            log.write(e);
            return 1;
        }
        if (service != nullptr) {
            service->ready();
        }
#if defined(WOLNG_TEST_HOOKS)
        // Safety net for integration tests that fail before sending the stop datagram.
        if (const char* ms = std::getenv("WOLNG_TEST_EXIT_AFTER_MS")) {
            loop->add_timer(std::chrono::milliseconds(std::atoi(ms)), on_stop);
        }
#endif
        loop->run();
        if (service != nullptr) {
            service->stopping();
        }
        receiver.stop();
        return 0;
    };
    if (service_mode) {
        return run_service([&](ServiceHost& host) { return body(&host); });
    }
    return body(nullptr);
}

ServiceCliEnv platform_cli_env(const ModuleSet& modules, const Translator* translator)
{
    ServiceCliEnv env;
#if defined(_WIN32)
    env.config_option = false;
#endif
    env.make_store = [](const std::string& file) { return make_service_store(file); };
    env.is_admin = [] {
#if defined(WOLNG_TEST_HOOKS)
        if (std::getenv("WOLNG_TEST_ROOT") != nullptr) {
            return true;
        }
#endif
        return is_admin();
    };
    env.random = [](std::span<std::uint8_t> out) { system_random(out); };
    env.host_name = [] { return host_name(); };
    env.read_stdin = read_all_stdin;
    env.run = [modules](const RunOptions& options) { return run_daemon(options, false, modules); };
    env.service = [modules] { return run_daemon(RunOptions{}, true, modules); };
    env.modules = [modules] {
        CliLog cli;
        std::vector<ModuleInfo> out;
        with_loaded(modules, cli.log, &out);
        std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
        return out;
    };
    env.scan = [builtin = modules, translator](const ServiceConfig& config, const SecretMap& secrets) {
        CliLog cli;
        const auto modules = with_loaded(builtin, cli.log);
        CliModuleHost host(translator, secrets);
        std::vector<std::unique_ptr<Module>> list;
        for (const auto& make : modules.modules) {
            list.push_back(make(host));
        }
        for (const auto& p : config.profiles) {
            list.push_back(modules.profiles(host, p));
        }
        std::vector<Module*> configured;
        for (const auto& m : list) {
            m->configure(config);
            configured.push_back(m.get());
        }
        auto out = scan_modules(configured, host.loop(), translator);
        for (const auto& m : list) {
            m->stop();
        }
        return out;
    };
    env.translator = translator;
    env.out = &std::cout;
    env.err = &std::cerr;
    return env;
}

int service_main(int argc, char** argv, const ModuleSet& modules)
{
    init_console();
    auto translator = make_translator();
    auto env = platform_cli_env(modules, translator.get());
    return service_cli(command_line_args(argc, argv), env);
}

} // namespace wolng
