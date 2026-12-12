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

#include "core/secret.hpp"
#include "platform/console.hpp"
#include "platform/host_hooks.hpp"
#include "platform/windows/api.hpp"
#include "platform/windows/host_windows.hpp"
#include "platform/windows/module_loader.hpp"
#include "platform/windows/registry_store.hpp"
#include "platform/windows/translator_windows.hpp"

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <mutex>

namespace wolng {

namespace {

// Windows service and event source (SVC-1).
std::wstring service_name()
{
    return L"WOLng";
}

// SCM state of the running service; there is one per process.
struct ScmState {
    const std::function<int(ServiceHost&)>* body = nullptr;
    SERVICE_STATUS_HANDLE handle = nullptr;
    SERVICE_STATUS status{};
    std::mutex mutex;
    std::function<void()> on_stop;
    int exit_code = 0;
};

ScmState& scm()
{
    static ScmState state;
    return state;
}

void report(DWORD state, DWORD exit_code = 0)
{
    auto& s = scm();
    s.status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    s.status.dwCurrentState = state;
    s.status.dwControlsAccepted = state == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN : 0;
    s.status.dwWin32ExitCode = exit_code == 0 ? NO_ERROR : ERROR_SERVICE_SPECIFIC_ERROR;
    s.status.dwServiceSpecificExitCode = exit_code;
    s.status.dwWaitHint = state == SERVICE_RUNNING || state == SERVICE_STOPPED ? 0 : 10000;
    win_api().SetServiceStatus(s.handle, &s.status);
}

class ScmHost final : public ServiceHost {
public:
    void ready() override { report(SERVICE_RUNNING); }
    void stopping() override { report(SERVICE_STOP_PENDING); }
    void set_stop_handler(std::function<void()> on_stop) override
    {
        std::lock_guard lock(scm().mutex);
        scm().on_stop = std::move(on_stop);
    }
};

DWORD WINAPI control_handler(DWORD control, DWORD, LPVOID, LPVOID)
{
    if (control == SERVICE_CONTROL_STOP || control == SERVICE_CONTROL_SHUTDOWN) {
        report(SERVICE_STOP_PENDING);
        std::function<void()> stop;
        {
            std::lock_guard lock(scm().mutex);
            stop = scm().on_stop;
        }
        if (stop) {
            stop();
        }
        return NO_ERROR;
    }
    return control == SERVICE_CONTROL_INTERROGATE ? NO_ERROR : ERROR_CALL_NOT_IMPLEMENTED;
}

void WINAPI service_entry(DWORD, LPWSTR*)
{
    auto& s = scm();
    const auto name = service_name();
    s.handle = win_api().RegisterServiceCtrlHandlerExW(name.c_str(), control_handler, nullptr);
    if (s.handle == nullptr) {
        s.exit_code = 1;
        return;
    }
    report(SERVICE_START_PENDING);
    ScmHost host;
    s.exit_code = (*s.body)(host);
    report(SERVICE_STOPPED, static_cast<DWORD>(s.exit_code));
}

std::function<void()>& console_stop()
{
    static std::function<void()> fn;
    return fn;
}

BOOL WINAPI console_handler(DWORD type)
{
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        console_stop()();
        return TRUE;
    }
    return FALSE;
}

class EventLogSink final : public LogSink {
public:
    EventLogSink() : source_(win_api().RegisterEventSourceW(nullptr, service_name().c_str())) {}

    ~EventLogSink() override
    {
        if (source_ != nullptr) {
            DeregisterEventSource(source_);
        }
    }

    void write(const Event& event) override
    {
        const WORD type = event.level == Level::error  ? EVENTLOG_ERROR_TYPE
                          : event.level == Level::warn ? EVENTLOG_WARNING_TYPE
                                                       : EVENTLOG_INFORMATION_TYPE;
        const auto text = to_wide(format_event(event));
        const wchar_t* strings[] = {text.c_str()};
        win_api().ReportEventW(source_, type, 0, event_id(event.name), nullptr, 1, 0, strings, nullptr);
    }

private:
    HANDLE source_;
};

class MessageTableTranslator final : public Translator {
public:
    explicit MessageTableTranslator(LANGID language) : language_(language) {}

    std::optional<std::string> lookup(std::string_view id) const override
    {
        const auto index = builtin_index(id);
        if (!index) {
            return std::nullopt;
        }
        const auto message = static_cast<DWORD>(catalog_message_base + *index);
        const LANGID languages[] = {language_,
                                    static_cast<LANGID>(MAKELANGID(PRIMARYLANGID(language_), SUBLANG_DEFAULT))};
        for (const LANGID language : languages) {
            wchar_t* buffer = nullptr;
            const DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_HMODULE |
                                               FORMAT_MESSAGE_IGNORE_INSERTS,
                                           nullptr, message, language, reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
            if (n == 0) {
                continue;
            }
            std::wstring text(buffer, n);
            LocalFree(buffer);
            // The message compiler ends every line with CR LF.
            std::wstring out;
            for (const wchar_t c : text) {
                if (c != L'\r') {
                    out.push_back(c);
                }
            }
            out.pop_back();
            return to_utf8(out);
        }
        return std::nullopt;
    }

private:
    LANGID language_;
};

std::wstring test_root()
{
#if defined(WOLNG_TEST_HOOKS)
    if (const char* root = std::getenv("WOLNG_TEST_ROOT")) {
        return L"Software\\" + to_wide(root);
    }
#endif
    return {};
}

} // namespace

std::unique_ptr<ServiceStore> make_service_store(const std::string&)
{
    const auto test = test_root();
    if (!test.empty()) {
        return std::make_unique<RegistryStore>(
            HKEY_CURRENT_USER, test, std::vector<std::wstring>{administrators_sid(), system_sid(), current_user_sid()});
    }
    return std::make_unique<RegistryStore>(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOLng",
                                           std::vector<std::wstring>{administrators_sid(), system_sid()});
}

std::unique_ptr<ModuleLoader> make_module_loader()
{
    std::vector<std::wstring> trusted{administrators_sid(), system_sid(), trusted_installer_sid()};
#if defined(WOLNG_TEST_HOOKS)
    if (const char* dir = std::getenv("WOLNG_TEST_MODULE_DIR")) {
        trusted.push_back(current_user_sid());
        return std::make_unique<WindowsModuleLoader>(dir, std::move(trusted));
    }
#endif
    std::string base = "C:\\Program Files";
    wchar_t* path = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &path))) {
        base = to_utf8(path);
    }
    CoTaskMemFree(path);
    return std::make_unique<WindowsModuleLoader>(base + "\\WOLng\\modules", std::move(trusted));
}

std::unique_ptr<HostControl> make_host_control(EventLoop& loop, ProcessRunner&, Logger& log)
{
#if defined(WOLNG_TEST_HOOKS)
    return std::make_unique<LoggingHostControl>(loop, log);
#else
    (void)log;
    return std::make_unique<WindowsHostControl>(loop);
#endif
}

Status install_stop_handlers(EventLoop&, std::function<void()> on_stop, std::function<void()>)
{
    console_stop() = std::move(on_stop);
    if (!win_api().SetConsoleCtrlHandler(console_handler, TRUE)) {
        return make_error("err_system", {"SetConsoleCtrlHandler", win_error_text(GetLastError())});
    }
    return ok_status();
}

int run_service(const std::function<int(ServiceHost&)>& body)
{
    auto& s = scm();
    s.body = &body;
    auto name = service_name();
    SERVICE_TABLE_ENTRYW table[] = {{name.data(), service_entry}, {nullptr, nullptr}};
    if (!win_api().StartServiceCtrlDispatcherW(table)) {
        const DWORD error = GetLastError();
        std::cerr << render(make_translator().get(), "err_service_console",
                            {std::to_string(error) + ": " + win_error_text(error)})
                  << '\n';
        return 1;
    }
    return s.exit_code;
}

std::unique_ptr<LogSink> make_service_sink()
{
    return std::make_unique<EventLogSink>();
}

std::unique_ptr<Translator> make_message_table_translator(LANGID language)
{
    return std::make_unique<MessageTableTranslator>(language);
}

std::unique_ptr<Translator> make_translator()
{
    return make_message_table_translator(GetUserDefaultUILanguage());
}

bool is_admin()
{
    BYTE buffer[SECURITY_MAX_SID_SIZE];
    DWORD size = sizeof buffer;
    BOOL member = FALSE;
    return CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, buffer, &size) &&
           win_api().CheckTokenMembership(nullptr, buffer, &member) && member;
}

std::string host_name()
{
    wchar_t buffer[256];
    DWORD size = 256;
    if (!win_api().GetComputerNameExW(ComputerNameDnsHostname, buffer, &size)) {
        return "localhost";
    }
    return to_utf8(std::wstring(buffer, size));
}

void init_console()
{
    SetConsoleOutputCP(CP_UTF8);
}

std::vector<std::string> command_line_args(int, char**)
{
    int count = 0;
    wchar_t** list = CommandLineToArgvW(GetCommandLineW(), &count);
    std::vector<std::string> out;
    for (int i = 1; i < count; ++i) {
        out.push_back(to_utf8(list[i]));
    }
    LocalFree(list);
    return out;
}

std::string default_sender_config()
{
    // SD-3: %APPDATA%, else the roaming application data folder.
    std::string base = ".";
    if (const wchar_t* env = _wgetenv(L"APPDATA"); env != nullptr && env[0] != L'\0') {
        base = to_utf8(env);
    } else {
        wchar_t* path = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &path))) {
            base = to_utf8(path);
        }
        CoTaskMemFree(path);
    }
    return base + "\\WOLng\\wolng.conf";
}

Expected<std::string> read_private_file(const std::string& path)
{
    auto& api = win_api();
    const auto wide = to_wide(path);
    const HANDLE file = api.CreateFileW(wide.c_str(), GENERIC_READ | READ_CONTROL, FILE_SHARE_READ, nullptr,
                                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
            return std::string();
        }
        return make_error("err_file", {"open", path, win_error_text(error)});
    }
    PSID owner = nullptr;
    PACL dacl = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    bool trusted = api.GetSecurityInfo(file, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                                       &owner, nullptr, &dacl, nullptr, &sd) == ERROR_SUCCESS;
    // SD-4: only the user, SYSTEM and Administrators may read or write (E-40).
    trusted = trusted && trusted_security(owner, dacl, {current_user_sid(), system_sid(), administrators_sid()},
                                          FILE_GENERIC_READ | FILE_GENERIC_WRITE | GENERIC_READ | GENERIC_WRITE |
                                              GENERIC_ALL | WRITE_DAC | WRITE_OWNER);
    LocalFree(sd);
    std::string text;
    char buffer[4096];
    DWORD n = 0;
    while (trusted && api.ReadFile(file, buffer, sizeof buffer, &n, nullptr) && n > 0) {
        text.append(buffer, n);
    }
    secure_zero(buffer, sizeof buffer);
    CloseHandle(file);
    if (!trusted) {
        return make_error("err_insecure_file",
                          {path, "icacls \"" + path + "\" /inheritance:r /grant:r \"%USERNAME%:F\""});
    }
    return text;
}

Status write_private_file(const std::string& path, const std::string& content)
{
    auto& api = win_api();
    for (std::size_t pos = path.find('\\', 3); pos != std::string::npos; pos = path.find('\\', pos + 1)) {
        api.CreateDirectoryW(to_wide(path.substr(0, pos)).c_str(), nullptr);
    }
    const auto user = current_user_sid();
    const auto sddl = L"O:" + user + L"D:P(A;;FA;;;" + user + L")";
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) {
        return make_error("err_system", {"ConvertStringSecurityDescriptor", win_error_text(GetLastError())});
    }
    SECURITY_ATTRIBUTES sa{sizeof sa, sd, FALSE};
    const auto tmp = to_wide(path + ".tmp");
    const HANDLE file =
        api.CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    LocalFree(sd);
    if (file == INVALID_HANDLE_VALUE) {
        return make_error("err_file", {"create", path, win_error_text(GetLastError())});
    }
    DWORD written = 0;
    const bool ok = api.WriteFile(file, content.data(), static_cast<DWORD>(content.size()), &written, nullptr) &&
                    written == content.size() && api.FlushFileBuffers(file);
    const DWORD error = GetLastError();
    CloseHandle(file);
    if (!ok ||
        !api.MoveFileExW(tmp.c_str(), to_wide(path).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return make_error("err_file", {"write", path, win_error_text(ok ? GetLastError() : error)});
    }
    return ok_status();
}

} // namespace wolng
