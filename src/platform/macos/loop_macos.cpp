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

#include "platform/macos/api.hpp"
#include "platform/posix/api.hpp"
#include "platform/posix/loop.hpp"

#include <atomic>
#include <cerrno>
#include <deque>
#include <map>
#include <mutex>
#include <stdexcept>

namespace wolng {

namespace {

constexpr uintptr_t wake_ident = 1;

Error system_error(const char* what, int error)
{
    return make_error("err_system", {what, errno_text(error)});
}

struct Key {
    int16_t filter;
    uintptr_t ident;
    bool operator<(const Key& o) const { return filter != o.filter ? filter < o.filter : ident < o.ident; }
};

class KqueueLoop final : public PosixLoop {
public:
    KqueueLoop()
    {
        kq_ = mac_api().kqueue();
        if (kq_ < 0) {
            throw std::runtime_error("kqueue");
        }
        struct kevent ev;
        EV_SET(&ev, wake_ident, EVFILT_USER, EV_ADD | EV_CLEAR, 0, 0, nullptr);
        if (mac_api().kevent(kq_, &ev, 1, nullptr, 0, nullptr) != 0) {
            posix_api().close(kq_);
            throw std::runtime_error("kevent");
        }
    }

    ~KqueueLoop() override
    {
        for (int fd : owned_) {
            posix_api().close(fd);
        }
        posix_api().close(kq_);
    }

    void run() override
    {
        run_events();
        stopped_ = false;
    }

    void run_events()
    {
        while (!stopped_ && !left_.empty()) {
            const auto ev = left_.front();
            left_.pop_front();
            dispatch(ev);
        }
        struct kevent events[16];
        while (!stopped_) {
            const int n = mac_api().kevent(kq_, nullptr, 0, events, 16, nullptr);
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return;
            }
            int i = 0;
            for (; i < n && !stopped_; ++i) {
                dispatch(events[i]);
            }
            // kqueue does not deliver these again (EV_CLEAR, EV_ONESHOT); the next run() handles them.
            left_.insert(left_.end(), events + i, events + n);
        }
    }

    void stop() override
    {
        stopped_ = true;
        wake();
    }

    void post(std::function<void()> fn) override
    {
        {
            std::lock_guard lock(mutex_);
            posted_.push_back(std::move(fn));
        }
        wake();
    }

    TimerId add_timer(std::chrono::milliseconds delay, std::function<void()> fn) override
    {
        const TimerId id = ++next_timer_;
        struct kevent ev;
        EV_SET(&ev, id, EVFILT_TIMER, EV_ADD | EV_ONESHOT, 0, std::max<long long>(delay.count(), 1), nullptr);
        if (mac_api().kevent(kq_, &ev, 1, nullptr, 0, nullptr) != 0) {
            throw std::runtime_error("kevent timer");
        }
        handlers_[{EVFILT_TIMER, id}] = [this, id, fn = std::move(fn)] {
            handlers_.erase({EVFILT_TIMER, id});
            fn();
        };
        return id;
    }

    void cancel_timer(TimerId id) override
    {
        if (handlers_.erase({EVFILT_TIMER, id}) == 0) {
            return;
        }
        struct kevent ev;
        EV_SET(&ev, id, EVFILT_TIMER, EV_DELETE, 0, 0, nullptr);
        mac_api().kevent(kq_, &ev, 1, nullptr, 0, nullptr);
    }

    Status watch_fd(int fd, std::function<void()> readable) override
    {
        return add(EVFILT_READ, static_cast<uintptr_t>(fd), 0, std::move(readable), "kevent read");
    }

    void unwatch_fd(int fd) override
    {
        if (handlers_.erase({EVFILT_READ, static_cast<uintptr_t>(fd)}) == 0) {
            return;
        }
        struct kevent ev;
        EV_SET(&ev, fd, EVFILT_READ, EV_DELETE, 0, 0, nullptr);
        mac_api().kevent(kq_, &ev, 1, nullptr, 0, nullptr);
    }

    Status watch_exit(int pid, std::function<void()> on_exit) override
    {
        const Key key{EVFILT_PROC, static_cast<uintptr_t>(pid)};
        return add(
            EVFILT_PROC, static_cast<uintptr_t>(pid), NOTE_EXIT,
            [this, key, on_exit = std::move(on_exit)] {
                handlers_.erase(key);
                on_exit();
            },
            "kevent proc");
    }

    Status watch_directory(const std::string& path, std::function<void()> on_change) override
    {
        const int fd = posix_api().open(path.c_str(), O_EVTONLY | O_CLOEXEC);
        if (fd < 0) {
            return system_error("open", errno);
        }
        auto st = add(EVFILT_VNODE, static_cast<uintptr_t>(fd),
                      NOTE_WRITE | NOTE_EXTEND | NOTE_ATTRIB | NOTE_RENAME | NOTE_DELETE, std::move(on_change),
                      "kevent vnode");
        if (!st) {
            posix_api().close(fd);
            return st;
        }
        owned_.push_back(fd);
        return st;
    }

    Status watch_signals(const std::vector<int>& signals, std::function<void(int)> on_signal) override
    {
        for (int s : signals) {
            ::signal(s, SIG_IGN);
            auto st =
                add(EVFILT_SIGNAL, static_cast<uintptr_t>(s), 0, [s, on_signal] { on_signal(s); }, "kevent signal");
            if (!st) {
                return st;
            }
        }
        return ok_status();
    }

private:
    Status add(int16_t filter, uintptr_t ident, uint32_t fflags, std::function<void()> fn, const char* what)
    {
        struct kevent ev;
        EV_SET(&ev, ident, filter, EV_ADD | EV_CLEAR, fflags, 0, nullptr);
        if (mac_api().kevent(kq_, &ev, 1, nullptr, 0, nullptr) != 0) {
            return system_error(what, errno);
        }
        handlers_[{filter, ident}] = std::move(fn);
        return ok_status();
    }

    void wake()
    {
        struct kevent ev;
        EV_SET(&ev, wake_ident, EVFILT_USER, 0, NOTE_TRIGGER, 0, nullptr);
        mac_api().kevent(kq_, &ev, 1, nullptr, 0, nullptr);
    }

    void dispatch(const struct kevent& ev)
    {
        if (ev.filter == EVFILT_USER) {
            std::vector<std::function<void()>> posted;
            {
                std::lock_guard lock(mutex_);
                posted.swap(posted_);
            }
            for (auto& fn : posted) {
                fn();
            }
            return;
        }
        const auto it = handlers_.find({ev.filter, ev.ident});
        if (it != handlers_.end()) {
            auto fn = it->second;
            fn();
        }
    }

    int kq_ = -1;
    std::atomic<bool> stopped_{false};
    std::deque<struct kevent> left_;
    std::mutex mutex_;
    std::vector<std::function<void()>> posted_;
    std::map<Key, std::function<void()>> handlers_;
    std::vector<int> owned_;
    TimerId next_timer_ = 1;
};

} // namespace

std::unique_ptr<EventLoop> make_event_loop()
{
    return std::make_unique<KqueueLoop>();
}

} // namespace wolng
