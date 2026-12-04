// SPDX-License-Identifier: AGPL-3.0-or-later
#include "service/daemon.hpp"

#include "platform/console.hpp"
#include "platform/crypto.hpp"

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

} // namespace

int run_daemon(ProgramKind kind, const RunOptions& options, bool service_mode, const ExtensionFactory& extension)
{
    const auto body = [&](ServiceHost* service) -> int {
        auto sink = service_mode ? make_service_sink(kind) : make_console_sink();
        Logger log(*sink, options.level.value_or(Level::info));
        auto loop = make_event_loop();
        auto runner = make_process_runner(*loop);
        auto store = make_service_store(kind, options.config_file);
        auto network = make_network_monitor();
        auto host = make_host_control(*loop, *runner, log);
        auto translator = make_translator();
        auto ext = extension ? extension(*loop, *runner, log, translator.get()) : nullptr;

        ReceiverDeps deps;
        deps.kind = kind;
        deps.log = &log;
        deps.clock = &system_clock();
        deps.loop = loop.get();
        deps.network = network.get();
        deps.store = store.get();
        deps.host = host.get();
        deps.hmac = &system_hmac();
        deps.translator = translator.get();
        deps.extension = ext.get();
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
        return run_service(kind, [&](ServiceHost& host) { return body(&host); });
    }
    return body(nullptr);
}

ServiceCliEnv platform_cli_env(ProgramKind kind, const ExtensionFactory& extension)
{
    ServiceCliEnv env;
    env.kind = kind;
#if defined(_WIN32)
    env.config_option = false;
#endif
    env.make_store = [kind](const std::string& file) { return make_service_store(kind, file); };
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
    env.host_macs = [] {
        std::set<Mac> macs;
        auto list = make_network_monitor()->interfaces();
        if (list) {
            for (const auto& nic : *list) {
                if (!nic.loopback && nic.mac && is_usable_mac(*nic.mac)) {
                    macs.insert(*nic.mac);
                }
            }
        }
        return macs;
    };
    env.read_stdin = read_all_stdin;
    env.run = [kind, extension](const RunOptions& options) { return run_daemon(kind, options, false, extension); };
    env.service = [kind, extension] { return run_daemon(kind, RunOptions{}, true, extension); };
    env.out = &std::cout;
    env.err = &std::cerr;
    return env;
}

int service_main(ProgramKind kind, int argc, char** argv, const ExtensionFactory& extension,
                 const std::function<void(ServiceCliEnv&)>& customize)
{
    init_console();
    auto translator = make_translator();
    auto env = platform_cli_env(kind, extension);
    env.translator = translator.get();
    if (customize) {
        customize(env);
    }
    return service_cli(command_line_args(argc, argv), env);
}

} // namespace wolng
