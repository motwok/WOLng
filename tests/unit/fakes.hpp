// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "core/ini.hpp"
#include "core/keys.hpp"
#include "core/otp.hpp"
#include "core/packet.hpp"
#include "platform/crypto.hpp"
#include "platform/platform.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace wolng::test {

class FakeClock : public Clock {
public:
    std::int64_t unix_time() const override { return unix; }
    SteadyTime steady() const override { return SteadyTime{} + std::chrono::seconds(unix - 1700000000); }
    std::int64_t unix = 1700000000;
};

class FakeLoop : public EventLoop {
public:
    void run() override { run_posted(); }
    void stop() override { stopped = true; }
    void post(std::function<void()> fn) override { posted.push_back(std::move(fn)); }
    TimerId add_timer(std::chrono::milliseconds delay, std::function<void()> fn) override
    {
        timers[++next] = {delay, std::move(fn)};
        return next;
    }
    void cancel_timer(TimerId id) override { timers.erase(id); }

    void run_posted()
    {
        while (!posted.empty()) {
            auto fn = std::move(posted.front());
            posted.erase(posted.begin());
            fn();
        }
    }
    void fire_timers()
    {
        auto copy = std::move(timers);
        timers.clear();
        for (auto& [id, t] : copy) {
            t.second();
        }
        run_posted();
    }

    bool stopped = false;
    std::vector<std::function<void()>> posted;
    std::map<TimerId, std::pair<std::chrono::milliseconds, std::function<void()>>> timers;
    TimerId next = 0;
};

class CaptureSink : public LogSink {
public:
    void write(const Event& e) override { events.push_back(e); }
    std::size_t count(const std::string& name) const
    {
        return static_cast<std::size_t>(
            std::count_if(events.begin(), events.end(), [&](const Event& e) { return e.name == name; }));
    }
    const Event* last(const std::string& name) const
    {
        for (auto it = events.rbegin(); it != events.rend(); ++it) {
            if (it->name == name) {
                return &*it;
            }
        }
        return nullptr;
    }
    std::string field(const std::string& name, const std::string& key) const
    {
        const auto* e = last(name);
        const auto* v = e == nullptr ? nullptr : e->find(key);
        return v == nullptr ? std::string() : *v;
    }
    std::vector<Event> events;
};

class FakeListener : public UdpListener {
public:
    Status open(std::uint16_t port, Family family) override
    {
        if (fail.count({port, family}) != 0) {
            return make_error("err_socket", {"bind", std::to_string(port), "IPv4", "busy"});
        }
        opened.insert({port, family});
        return ok_status();
    }
    void close(std::uint16_t port, Family family) override { opened.erase({port, family}); }
    bool is_open(std::uint16_t port, Family family) const override { return opened.count({port, family}) != 0; }

    std::set<std::pair<std::uint16_t, Family>> opened;
    std::set<std::pair<std::uint16_t, Family>> fail;
};

class FakeNetwork : public NetworkMonitor {
public:
    Expected<std::vector<NetInterface>> interfaces() override
    {
        if (fail_list) {
            return make_error("err_system", {"getifaddrs", "x"});
        }
        return list;
    }
    Status start(EventLoop&, std::function<void()> fn) override
    {
        if (fail_start) {
            return make_error("err_system", {"netlink", "x"});
        }
        on_change = std::move(fn);
        return ok_status();
    }
    void stop() override { stopped = true; }

    std::vector<NetInterface> list;
    bool fail_list = false;
    bool fail_start = false;
    bool stopped = false;
    std::function<void()> on_change;
};

class FakeStore : public ServiceStore {
public:
    std::string describe() const override { return "fake"; }
    Status check_trust() override
    {
        if (untrusted) {
            return make_error("err_not_trusted", {"fake"});
        }
        return ok_status();
    }
    Expected<IniParse> read_config() override { return read(config, "conf"); }
    Status set_config(const SectionInfo& section, const std::string& arg, const KeyInfo& key,
                      const std::vector<std::string>& values) override
    {
        if (fail_write) {
            return make_error("err_file", {"write", "conf", "x"});
        }
        config = ini_set(config, section.name, arg, key.name, values,
                         [](std::string_view a, std::string_view b) { return a == b; });
        return ok_status();
    }
    Expected<IniParse> read_targets() override { return read(targets, "targets"); }
    Status write_targets(const TargetMap& t) override
    {
        if (fail_write) {
            return make_error("err_file", {"write", "targets", "x"});
        }
        targets = write_ini(targets_document(t));
        return ok_status();
    }
    Expected<IniParse> read_keys() override { return read(keys, "keys"); }
    Status write_keys(const KeyMap& k) override
    {
        if (fail_write || fail_write_keys) {
            return make_error("err_file", {"write", "keys", "x"});
        }
        keys = write_ini(keys_document(k));
        return ok_status();
    }
    Status watch(EventLoop&, std::function<void()> fn) override
    {
        if (fail_watch) {
            return make_error("err_system", {"inotify", "x"});
        }
        on_change = std::move(fn);
        return ok_status();
    }

    Expected<IniParse> read(const std::string& text, const char* name) const
    {
        if (fail_read) {
            return make_error("err_file", {"read", name, "x"});
        }
        return parse_ini(text, name);
    }

    std::string config;
    std::string targets;
    std::string keys;
    bool untrusted = false;
    bool fail_read = false;
    bool fail_write = false;
    bool fail_write_keys = false;
    bool fail_watch = false;
    std::function<void()> on_change;
};

class FakeHost : public HostControl {
public:
    void schedule(Action action, std::uint32_t delay, const std::string& message,
                  std::function<void(Status)> done) override
    {
        scheduled.push_back({action, delay, message});
        done(schedule_result);
    }
    void cancel(std::function<void(Expected<bool>)> done) override
    {
        ++cancels;
        done(cancel_result);
    }

    struct Call {
        Action action;
        std::uint32_t delay;
        std::string message;
    };
    std::vector<Call> scheduled;
    int cancels = 0;
    Status schedule_result = ok_status();
    Expected<bool> cancel_result = true;
};

inline const char* test_key_b32 = "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ";

inline std::vector<std::uint8_t> test_key()
{
    const auto secret = parse_secret(test_key_b32);
    return {secret->bytes().begin(), secret->bytes().end()};
}

} // namespace wolng::test
