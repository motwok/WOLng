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

#include "platform/linux/api.hpp"
#include "platform/posix/api.hpp"
#include "platform/posix/loop.hpp"

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <map>
#include <mutex>

namespace wolng {

namespace {

Error system_error(const char* what, int error)
{
    return make_error("err_system", {what, errno_text(error)});
}

class EpollLoop final : public PosixLoop {
public:
    EpollLoop()
    {
        auto& api = linux_api();
        ep_ = api.epoll_create1(EPOLL_CLOEXEC);
        wake_ = api.eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (ep_ < 0 || wake_ < 0) {
            throw std::runtime_error("epoll");
        }
        add(wake_);
    }

    ~EpollLoop() override
    {
        for (const auto& [id, fd] : timers_) {
            posix_api().close(fd);
        }
        for (int fd : owned_) {
            posix_api().close(fd);
        }
        posix_api().close(wake_);
        posix_api().close(ep_);
    }

    void run() override
    {
        run_events();
        stopped_ = false;
    }

    void run_events()
    {
        epoll_event events[16];
        while (!stopped_) {
            const int n = linux_api().epoll_wait(ep_, events, 16, -1);
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return;
            }
            for (int i = 0; i < n && !stopped_; ++i) {
                dispatch(events[i].data.fd);
            }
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
        auto& api = linux_api();
        const int fd = api.timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
        if (fd < 0) {
            throw std::runtime_error("timerfd_create");
        }
        itimerspec spec{};
        const auto ms = delay.count() <= 0 ? 1 : delay.count();
        spec.it_value.tv_sec = static_cast<time_t>(ms / 1000);
        spec.it_value.tv_nsec = static_cast<long>((ms % 1000) * 1000000);
        if (api.timerfd_settime(fd, 0, &spec, nullptr) != 0) {
            posix_api().close(fd);
            throw std::runtime_error("timerfd_settime");
        }
        const TimerId id = ++next_timer_;
        timers_[id] = fd;
        handlers_[fd] = [this, id, fd, fn = std::move(fn)] {
            std::uint64_t ticks = 0;
            posix_api().read(fd, &ticks, sizeof ticks);
            cancel_timer(id);
            fn();
        };
        add(fd);
        return id;
    }

    void cancel_timer(TimerId id) override
    {
        const auto it = timers_.find(id);
        if (it == timers_.end()) {
            return;
        }
        const int fd = it->second;
        timers_.erase(it);
        unwatch_fd(fd);
        posix_api().close(fd);
    }

    Status watch_fd(int fd, std::function<void()> readable) override
    {
        epoll_event ev{};
        ev.events = EPOLLIN;
        ev.data.fd = fd;
        if (linux_api().epoll_ctl(ep_, EPOLL_CTL_ADD, fd, &ev) != 0) {
            return system_error("epoll_ctl", errno);
        }
        handlers_[fd] = std::move(readable);
        return ok_status();
    }

    void unwatch_fd(int fd) override
    {
        handlers_.erase(fd);
        linux_api().epoll_ctl(ep_, EPOLL_CTL_DEL, fd, nullptr);
    }

    Status watch_exit(int pid, std::function<void()> on_exit) override
    {
        const int fd = linux_api().pidfd_open(pid, 0);
        if (fd < 0) {
            return system_error("pidfd_open", errno);
        }
        auto st = watch_fd(fd, [this, fd, on_exit = std::move(on_exit)] {
            unwatch_fd(fd);
            posix_api().close(fd);
            on_exit();
        });
        if (!st) {
            posix_api().close(fd);
        }
        return st;
    }

    Status watch_directory(const std::string& path, std::function<void()> on_change) override
    {
        auto& api = linux_api();
        const int fd = api.inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
        if (fd < 0) {
            return system_error("inotify_init1", errno);
        }
        if (api.inotify_add_watch(fd, path.c_str(),
                                  IN_CLOSE_WRITE | IN_MOVED_TO | IN_MOVED_FROM | IN_CREATE | IN_DELETE | IN_ATTRIB) <
            0) {
            const int error = errno;
            posix_api().close(fd);
            return system_error("inotify_add_watch", error);
        }
        return own(fd, [fd, on_change = std::move(on_change)] {
            alignas(inotify_event) char buffer[4096];
            while (posix_api().read(fd, buffer, sizeof buffer) > 0) {
            }
            on_change();
        });
    }

    Status watch_signals(const std::vector<int>& signals, std::function<void(int)> on_signal) override
    {
        sigset_t set;
        sigemptyset(&set);
        for (int s : signals) {
            sigaddset(&set, s);
        }
        auto& api = linux_api();
        if (api.pthread_sigmask(SIG_BLOCK, &set, nullptr) != 0) {
            return system_error("pthread_sigmask", EINVAL);
        }
        const int fd = api.signalfd(-1, &set, SFD_NONBLOCK | SFD_CLOEXEC);
        if (fd < 0) {
            return system_error("signalfd", errno);
        }
        return own(fd, [fd, on_signal = std::move(on_signal)] {
            signalfd_siginfo info{};
            while (posix_api().read(fd, &info, sizeof info) == static_cast<ssize_t>(sizeof info)) {
                on_signal(static_cast<int>(info.ssi_signo));
            }
        });
    }

private:
    void add(int fd)
    {
        epoll_event ev{};
        ev.events = EPOLLIN;
        ev.data.fd = fd;
        linux_api().epoll_ctl(ep_, EPOLL_CTL_ADD, fd, &ev);
    }

    Status own(int fd, std::function<void()> fn)
    {
        auto st = watch_fd(fd, std::move(fn));
        if (!st) {
            posix_api().close(fd);
            return st;
        }
        owned_.push_back(fd);
        return st;
    }

    void wake()
    {
        const std::uint64_t one = 1;
        posix_api().write(wake_, &one, sizeof one);
    }

    void dispatch(int fd)
    {
        if (fd == wake_) {
            std::uint64_t value = 0;
            posix_api().read(wake_, &value, sizeof value);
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
        const auto it = handlers_.find(fd);
        if (it != handlers_.end()) {
            auto fn = it->second;
            fn();
        }
    }

    int ep_ = -1;
    int wake_ = -1;
    std::atomic<bool> stopped_{false};
    std::mutex mutex_;
    std::vector<std::function<void()>> posted_;
    std::map<int, std::function<void()>> handlers_;
    std::map<TimerId, int> timers_;
    std::vector<int> owned_;
    TimerId next_timer_ = 0;
};

} // namespace

std::unique_ptr<EventLoop> make_event_loop()
{
    return std::make_unique<EpollLoop>();
}

} // namespace wolng
