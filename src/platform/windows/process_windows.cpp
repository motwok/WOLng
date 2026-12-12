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

#include "platform/windows/process_windows.hpp"
#include "platform/windows/loop_windows.hpp"

#include <atomic>
#include <cwchar>
#include <memory>

namespace wolng {

namespace {

constexpr std::size_t max_output = 64 * 1024;

struct Pipe {
    HANDLE read = INVALID_HANDLE_VALUE;
    IoOperation op;
    char buffer[4096];
    std::string* into = nullptr;
    bool eof = false;
};

struct Child {
    HANDLE process = nullptr;
    HANDLE wait = nullptr;
    Pipe out;
    Pipe err;
    bool exited = false;
    bool finished = false;
    ProcessResult result;
    EventLoop::TimerId timeout_timer = 0;
    EventLoop::TimerId drain_timer = 0;
    std::function<void(ProcessResult)> done;
};

// Creates an overlapped pipe; returns the inheritable write end.
HANDLE make_pipe(HANDLE& read)
{
    static std::atomic<unsigned> counter{0};
    const auto name =
        L"\\\\.\\pipe\\wolng-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++counter);
    read = win_api().CreateNamedPipeW(name.c_str(),
                                      PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                      PIPE_TYPE_BYTE | PIPE_WAIT, 1, 0, 65536, 0, nullptr);
    if (read == INVALID_HANDLE_VALUE) {
        return INVALID_HANDLE_VALUE;
    }
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    return win_api().CreateFileW(name.c_str(), GENERIC_WRITE, 0, &sa, OPEN_EXISTING, 0, nullptr);
}

// Environment block of the service with "extra" merged in; empty without extra variables.
std::wstring environment_block(const std::vector<std::string>& extra)
{
    if (extra.empty()) {
        return {};
    }
    std::vector<std::string> current;
    wchar_t* strings = GetEnvironmentStringsW();
    for (const wchar_t* p = strings; *p != L'\0'; p += std::wcslen(p) + 1) {
        current.push_back(to_utf8(p));
    }
    FreeEnvironmentStringsW(strings);
    std::wstring block;
    for (const auto& e : merge_environment(current, extra)) {
        block += to_wide(e);
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}

class WinProcessRunner final : public ProcessRunner {
public:
    explicit WinProcessRunner(WinLoop& loop) : loop_(loop) {}

    void run(const std::vector<std::string>& argv, std::chrono::seconds timeout,
             std::function<void(ProcessResult)> done) override
    {
        run_env(argv, {}, timeout, std::move(done));
    }

    void run_env(const std::vector<std::string>& argv, const std::vector<std::string>& env,
                 std::chrono::seconds timeout, std::function<void(ProcessResult)> done) override
    {
        auto child = std::make_shared<Child>();
        child->done = std::move(done);
        child->out.into = &child->result.out;
        child->err.into = &child->result.err;
        const HANDLE out_write = make_pipe(child->out.read);
        const HANDLE err_write = make_pipe(child->err.read);
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        const HANDLE null_in = win_api().CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                                                     OPEN_EXISTING, 0, nullptr);
        STARTUPINFOW si{};
        si.cb = sizeof si;
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = null_in;
        si.hStdOutput = out_write;
        si.hStdError = err_write;
        auto command = to_wide(windows_command_line(argv));
        const auto block = environment_block(env);
        PROCESS_INFORMATION pi{};
        const bool handles_ok =
            out_write != INVALID_HANDLE_VALUE && err_write != INVALID_HANDLE_VALUE && null_in != INVALID_HANDLE_VALUE;
        const BOOL started =
            handles_ok &&
            win_api().CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE,
                                     CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
                                     block.empty() ? nullptr : const_cast<wchar_t*>(block.data()), nullptr, &si, &pi);
        const DWORD error = GetLastError();
        for (HANDLE h : {out_write, err_write, null_in}) {
            if (h != INVALID_HANDLE_VALUE) {
                CloseHandle(h);
            }
        }
        if (!started) {
            close_pipes(*child);
            child->result.start_error = make_error("err_process_start", {argv[0], win_error_text(error)});
            loop_.post([child] { child->done(child->result); });
            return;
        }
        CloseHandle(pi.hThread);
        child->process = pi.hProcess;
        for (Pipe* p : {&child->out, &child->err}) {
            (void)loop_.associate(p->read);
            p->op.done = [this, child, p](DWORD bytes) { read_done(child, *p, bytes); };
            read(child, *p);
        }
        child->timeout_timer = loop_.add_timer(timeout, [child] {
            child->timeout_timer = 0;
            child->result.timed_out = true;
            win_api().TerminateProcess(child->process, 1);
        });
        const auto on_exit = [](PVOID context, BOOLEAN) {
            auto* holder = static_cast<Holder*>(context);
            holder->loop->post([holder] {
                auto child = holder->child;
                holder->self->exited(child);
                delete holder;
            });
        };
        auto* holder = new Holder{&loop_, this, child};
        if (!win_api().RegisterWaitForSingleObject(&child->wait, child->process, on_exit, holder, INFINITE,
                                                   WT_EXECUTEONLYONCE)) {
            delete holder;
            WaitForSingleObject(child->process, INFINITE);
            exited(child);
        }
    }

    void run_as(const std::string& user, const std::vector<std::string>& argv, std::chrono::seconds,
                std::function<void(ProcessResult)> done) override
    {
        ProcessResult r;
        r.start_error = make_error("err_run_as", {argv[0], user});
        loop_.post([r = std::move(r), done = std::move(done)] { done(r); });
    }

private:
    struct Holder {
        EventLoop* loop;
        WinProcessRunner* self;
        std::shared_ptr<Child> child;
    };

    static void close_pipes(Child& c)
    {
        for (Pipe* p : {&c.out, &c.err}) {
            if (p->read != INVALID_HANDLE_VALUE) {
                CloseHandle(p->read);
                p->read = INVALID_HANDLE_VALUE;
            }
            p->eof = true;
        }
    }

    void read(const std::shared_ptr<Child>& child, Pipe& p)
    {
        p.op.overlapped = OVERLAPPED{};
        if (!win_api().ReadFile(p.read, p.buffer, sizeof p.buffer, nullptr, &p.op.overlapped) &&
            GetLastError() != ERROR_IO_PENDING) {
            p.eof = true;
            maybe_finish(child);
        }
    }

    void read_done(const std::shared_ptr<Child>& child, Pipe& p, DWORD bytes)
    {
        if (bytes == 0) {
            p.eof = true;
            maybe_finish(child);
            return;
        }
        const auto room = max_output - std::min(max_output, p.into->size());
        p.into->append(p.buffer, std::min<std::size_t>(room, bytes));
        read(child, p);
    }

    void exited(const std::shared_ptr<Child>& child)
    {
        child->exited = true;
        DWORD code = 0;
        win_api().GetExitCodeProcess(child->process, &code);
        child->result.exit_code = static_cast<int>(code);
        // Grandchildren may keep the pipes open; stop reading after a short grace period.
        child->drain_timer = loop_.add_timer(std::chrono::seconds(2), [child] {
            child->drain_timer = 0;
            for (Pipe* p : {&child->out, &child->err}) {
                CancelIoEx(p->read, nullptr);
            }
        });
        maybe_finish(child);
    }

    void maybe_finish(const std::shared_ptr<Child>& child)
    {
        if (!child->exited || !child->out.eof || !child->err.eof || child->finished) {
            return;
        }
        child->finished = true;
        loop_.cancel_timer(child->timeout_timer);
        loop_.cancel_timer(child->drain_timer);
        UnregisterWaitEx(child->wait, nullptr);
        CloseHandle(child->process);
        close_pipes(*child);
        auto done = std::move(child->done);
        done(std::move(child->result));
    }

    WinLoop& loop_;
};

} // namespace

std::string windows_command_line(const std::vector<std::string>& argv)
{
    std::string out;
    for (const auto& arg : argv) {
        if (!out.empty()) {
            out.push_back(' ');
        }
        if (!arg.empty() && arg.find_first_of(" \t\n\v\"") == std::string::npos) {
            out += arg;
            continue;
        }
        out.push_back('"');
        std::size_t backslashes = 0;
        for (char c : arg) {
            if (c == '\\') {
                ++backslashes;
                continue;
            }
            if (c == '"') {
                out.append(backslashes * 2 + 1, '\\');
            } else {
                out.append(backslashes, '\\');
            }
            backslashes = 0;
            out.push_back(c);
        }
        out.append(backslashes * 2, '\\');
        out.push_back('"');
    }
    return out;
}

std::unique_ptr<ProcessRunner> make_process_runner(EventLoop& loop)
{
    return std::make_unique<WinProcessRunner>(static_cast<WinLoop&>(loop));
}

} // namespace wolng
