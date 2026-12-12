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
#include "platform/macos/host_macos.hpp"
#include "platform/posix/api.hpp"
#include "platform/posix/file_store.hpp"
#include "platform/posix/loop.hpp"
#include "platform/posix/module_loader.hpp"

#include <CoreFoundation/CoreFoundation.h>
#include <os/log.h>

#include <cstdlib>

namespace wolng {

namespace {

class LaunchdHost final : public ServiceHost {
public:
    void ready() override {}
    void stopping() override {}
    void set_stop_handler(std::function<void()>) override {}
};

class UnifiedLogSink final : public LogSink {
public:
    UnifiedLogSink() : log_(os_log_create("de.mo2000.wolng", std::string(daemon_name).c_str())) {}

    void write(const Event& event) override
    {
        static constexpr os_log_type_t types[] = {OS_LOG_TYPE_DEBUG, OS_LOG_TYPE_INFO, OS_LOG_TYPE_DEFAULT,
                                                  OS_LOG_TYPE_ERROR};
        os_log_with_type(log_, types[static_cast<int>(event.level)], "%{public}s", format_event(event).c_str());
    }

private:
    os_log_t log_;
};

// Localizable.strings in /usr/local/lib/wolng/WOLng.bundle (L10N-2).
class BundleTranslator final : public Translator {
public:
    explicit BundleTranslator(const std::string& path)
    {
        CFURLRef url = CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8*>(path.c_str()),
                                                               static_cast<CFIndex>(path.size()), true);
        bundle_ = url != nullptr ? CFBundleCreate(nullptr, url) : nullptr;
        if (url != nullptr) {
            CFRelease(url);
        }
    }

    ~BundleTranslator() override
    {
        if (bundle_ != nullptr) {
            CFRelease(bundle_);
        }
    }

    std::optional<std::string> lookup(std::string_view id) const override
    {
        if (bundle_ == nullptr) {
            return std::nullopt;
        }
        const std::string key_text(id);
        CFStringRef key = CFStringCreateWithCString(nullptr, key_text.c_str(), kCFStringEncodingUTF8);
        CFStringRef value = CFBundleCopyLocalizedString(bundle_, key, key, CFSTR("Localizable"));
        std::optional<std::string> out;
        if (value != nullptr && CFStringCompare(value, key, 0) != kCFCompareEqualTo) {
            char buffer[4096];
            if (CFStringGetCString(value, buffer, sizeof buffer, kCFStringEncodingUTF8)) {
                out = buffer;
            }
        }
        if (value != nullptr) {
            CFRelease(value);
        }
        CFRelease(key);
        return out;
    }

private:
    CFBundleRef bundle_ = nullptr;
};

} // namespace

std::unique_ptr<ServiceStore> make_service_store(const std::string& config_file)
{
#if defined(WOLNG_TEST_HOOKS)
    if (const char* root = std::getenv("WOLNG_TEST_ROOT")) {
        return std::make_unique<FileStore>(root, config_file, posix_api().geteuid());
    }
#endif
    return std::make_unique<FileStore>("/Library/Application Support/WOLng", config_file, 0);
}

std::unique_ptr<ModuleLoader> make_module_loader()
{
#if defined(WOLNG_TEST_HOOKS)
    if (const char* dir = std::getenv("WOLNG_TEST_MODULE_DIR")) {
        return std::make_unique<PosixModuleLoader>(dir, posix_api().geteuid(), "libwolng-", ".dylib");
    }
#endif
    return std::make_unique<PosixModuleLoader>("/usr/local/lib/wolng/modules", 0, "libwolng-", ".dylib");
}

std::unique_ptr<HostControl> make_host_control(EventLoop& loop, ProcessRunner& runner, Logger& log)
{
#if defined(WOLNG_TEST_HOOKS)
    (void)runner;
    return std::make_unique<LoggingHostControl>(loop, log);
#else
    (void)log;
    return std::make_unique<MacHostControl>(runner, loop, "/sbin/shutdown");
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
    LaunchdHost host;
    return body(host);
}

std::unique_ptr<LogSink> make_service_sink()
{
    return std::make_unique<UnifiedLogSink>();
}

std::unique_ptr<Translator> make_translator()
{
#if defined(WOLNG_TEST_HOOKS)
    if (const char* bundle = std::getenv("WOLNG_TEST_BUNDLE")) {
        return std::make_unique<BundleTranslator>(bundle);
    }
#endif
    return std::make_unique<BundleTranslator>("/usr/local/lib/wolng/WOLng.bundle");
}

} // namespace wolng
