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

#include "platform/windows/loop_windows.hpp"

#include <atomic>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace wolng {

namespace {

constexpr ULONG_PTR key_post = 1;
constexpr ULONG_PTR key_timer = 2;
constexpr ULONG_PTR key_io = 3;

class IocpLoop;

struct TimerContext {
    IocpLoop* loop = nullptr;
    EventLoop::TimerId id = 0;
    PTP_TIMER timer = nullptr;
    std::function<void()> fn;
};

class IocpLoop final : public WinLoop {
public:
    IocpLoop()
    {
        port_ = win_api().CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1);
        if (port_ == nullptr) {
            throw std::runtime_error("CreateIoCompletionPort");
        }
    }

    ~IocpLoop() override
    {
        while (!timers_.empty()) {
            cancel_timer(timers_.begin()->first);
        }
        CloseHandle(port_);
    }

    void run() override
    {
        run_events();
        stopped_ = false;
    }

    void run_events()
    {
        while (!stopped_ && !left_.empty()) {
            const auto e = left_.front();
            left_.pop_front();
            dispatch(e);
        }
        OVERLAPPED_ENTRY entries[16];
        while (!stopped_) {
            ULONG n = 0;
            if (!win_api().GetQueuedCompletionStatusEx(port_, entries, 16, &n, INFINITE, FALSE)) {
                return;
            }
            ULONG i = 0;
            for (; i < n && !stopped_; ++i) {
                dispatch(entries[i]);
            }
            // Dequeued completions are not delivered again; the next run() handles them.
            left_.insert(left_.end(), entries + i, entries + n);
        }
    }

    void stop() override
    {
        stopped_ = true;
        PostQueuedCompletionStatus(port_, 0, key_post, nullptr);
    }

    void post(std::function<void()> fn) override
    {
        {
            std::lock_guard lock(mutex_);
            posted_.push_back(std::move(fn));
        }
        PostQueuedCompletionStatus(port_, 0, key_post, nullptr);
    }

    TimerId add_timer(std::chrono::milliseconds delay, std::function<void()> fn) override
    {
        auto ctx = std::make_unique<TimerContext>();
        ctx->loop = this;
        ctx->id = ++next_timer_;
        ctx->fn = std::move(fn);
        ctx->timer = win_api().CreateThreadpoolTimer(&IocpLoop::on_timer, ctx.get(), nullptr);
        if (ctx->timer == nullptr) {
            throw std::runtime_error("CreateThreadpoolTimer");
        }
        ULARGE_INTEGER due{};
        due.QuadPart = static_cast<ULONGLONG>(-static_cast<LONGLONG>(std::max<long long>(delay.count(), 1) * 10000));
        FILETIME ft{due.LowPart, due.HighPart};
        SetThreadpoolTimer(ctx->timer, &ft, 0, 0);
        const auto id = ctx->id;
        timers_[id] = std::move(ctx);
        return id;
    }

    void cancel_timer(TimerId id) override
    {
        const auto it = timers_.find(id);
        if (it == timers_.end()) {
            return;
        }
        SetThreadpoolTimer(it->second->timer, nullptr, 0, 0);
        WaitForThreadpoolTimerCallbacks(it->second->timer, TRUE);
        CloseThreadpoolTimer(it->second->timer);
        timers_.erase(it);
    }

    Status associate(HANDLE handle) override
    {
        if (win_api().CreateIoCompletionPort(handle, port_, key_io, 0) == nullptr) {
            return make_error("err_system", {"CreateIoCompletionPort", win_error_text(GetLastError())});
        }
        return ok_status();
    }

private:
    static void CALLBACK on_timer(PTP_CALLBACK_INSTANCE, PVOID context, PTP_TIMER)
    {
        auto* ctx = static_cast<TimerContext*>(context);
        PostQueuedCompletionStatus(ctx->loop->port_, 0, key_timer, reinterpret_cast<LPOVERLAPPED>(ctx->id));
    }

    void dispatch(const OVERLAPPED_ENTRY& e)
    {
        if (e.lpCompletionKey == key_io) {
            auto* op = reinterpret_cast<IoOperation*>(e.lpOverlapped);
            auto done = op->done;
            done(e.dwNumberOfBytesTransferred);
            return;
        }
        if (e.lpCompletionKey == key_timer) {
            const auto id = reinterpret_cast<TimerId>(e.lpOverlapped);
            const auto it = timers_.find(id);
            if (it != timers_.end()) {
                auto fn = std::move(it->second->fn);
                cancel_timer(id);
                fn();
            }
            return;
        }
        std::vector<std::function<void()>> posted;
        {
            std::lock_guard lock(mutex_);
            posted.swap(posted_);
        }
        for (auto& fn : posted) {
            fn();
        }
    }

    HANDLE port_ = nullptr;
    std::atomic<bool> stopped_{false};
    std::deque<OVERLAPPED_ENTRY> left_;
    std::mutex mutex_;
    std::vector<std::function<void()>> posted_;
    std::map<TimerId, std::unique_ptr<TimerContext>> timers_;
    TimerId next_timer_ = 0;
};

} // namespace

std::unique_ptr<EventLoop> make_event_loop()
{
    return std::make_unique<IocpLoop>();
}

} // namespace wolng
