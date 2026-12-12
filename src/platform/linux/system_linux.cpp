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

#include "platform/host_hooks.hpp"
#include "platform/linux/translator_linux.hpp"
#include "platform/posix/api.hpp"
#include "platform/posix/file_store.hpp"
#include "platform/posix/host_posix.hpp"
#include "platform/posix/loop.hpp"
#include "platform/posix/module_loader.hpp"

#include <libintl.h>
#include <sys/un.h>

#include <clocale>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace wolng {

namespace {

// sd_notify without libsystemd (SVC-3).
void notify_systemd(const char* state)
{
    const char* path = std::getenv("NOTIFY_SOCKET");
    if (path == nullptr || path[0] == '\0' || std::strlen(path) >= sizeof(sockaddr_un::sun_path)) {
        return;
    }
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, path, std::strlen(path));
    if (addr.sun_path[0] == '@') {
        addr.sun_path[0] = '\0';
    }
    const auto length = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + std::strlen(path));
    auto& api = posix_api();
    const int fd = api.socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return;
    }
    api.sendto(fd, state, std::strlen(state), 0, reinterpret_cast<const sockaddr*>(&addr), length);
    api.close(fd);
}

class SystemdHost final : public ServiceHost {
public:
    void ready() override { notify_systemd("READY=1"); }
    void stopping() override { notify_systemd("STOPPING=1"); }
    void set_stop_handler(std::function<void()>) override {}
};

class JournalSink final : public LogSink {
public:
    void write(const Event& event) override
    {
        static constexpr int priorities[] = {7, 6, 4, 3};
        std::fprintf(stderr, "<%d>%s\n", priorities[static_cast<int>(event.level)], format_event(event).c_str());
        std::fflush(stderr);
    }
};

class GettextTranslator final : public Translator {
public:
    explicit GettextTranslator(const std::string& locale_dir)
    {
        std::setlocale(LC_ALL, "");
        bindtextdomain("wolng", locale_dir.c_str());
        bind_textdomain_codeset("wolng", "UTF-8");
    }

    std::optional<std::string> lookup(std::string_view id) const override
    {
        const std::string key(id);
        const char* text = dgettext("wolng", key.c_str());
        if (text == nullptr || key == text) {
            return std::nullopt;
        }
        return std::string(text);
    }
};

} // namespace

std::unique_ptr<ServiceStore> make_service_store(const std::string& config_file)
{
#if defined(WOLNG_TEST_HOOKS)
    if (const char* root = std::getenv("WOLNG_TEST_ROOT")) {
        return std::make_unique<FileStore>(root, config_file, posix_api().geteuid());
    }
#endif
    return std::make_unique<FileStore>("/etc/wolng", config_file, 0);
}

std::unique_ptr<ModuleLoader> make_module_loader()
{
#if defined(WOLNG_TEST_HOOKS)
    if (const char* dir = std::getenv("WOLNG_TEST_MODULE_DIR")) {
        return std::make_unique<PosixModuleLoader>(dir, posix_api().geteuid(), "libwolng-", ".so");
    }
#endif
    return std::make_unique<PosixModuleLoader>("/usr/lib/wolng/modules", 0, "libwolng-", ".so");
}

std::unique_ptr<HostControl> make_host_control(EventLoop& loop, ProcessRunner& runner, Logger& log)
{
#if defined(WOLNG_TEST_HOOKS)
    (void)runner;
    return std::make_unique<LoggingHostControl>(loop, log);
#else
    (void)log;
    return std::make_unique<LinuxHostControl>(runner, loop, "/usr/sbin/shutdown", "/run/systemd/shutdown/scheduled");
#endif
}

Status install_stop_handlers(EventLoop& loop, std::function<void()> on_stop, std::function<void()> on_reload)
{
    return static_cast<PosixLoop&>(loop).watch_signals(
        {SIGTERM, SIGINT, SIGHUP}, [on_stop = std::move(on_stop), on_reload = std::move(on_reload)](int signal) {
            if (signal == SIGHUP) {
                on_reload();
            } else {
                on_stop();
            }
        });
}

int run_service(const std::function<int(ServiceHost&)>& body)
{
    SystemdHost host;
    return body(host);
}

std::unique_ptr<LogSink> make_service_sink()
{
    return std::make_unique<JournalSink>();
}

std::unique_ptr<Translator> make_gettext_translator(const std::string& locale_dir)
{
    return std::make_unique<GettextTranslator>(locale_dir);
}

std::unique_ptr<Translator> make_translator()
{
    return make_gettext_translator("/usr/share/locale");
}

} // namespace wolng
