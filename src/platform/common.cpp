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
#include "platform/platform.hpp"

#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <iostream>
#include <iterator>
#include <set>
#include <thread>

namespace wolng {

namespace {

class SystemClock final : public Clock {
public:
    std::int64_t unix_time() const override
    {
        return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
            .count();
    }

    SteadyTime steady() const override { return std::chrono::steady_clock::now(); }
};

class ConsoleSink final : public LogSink {
public:
    void write(const Event& event) override
    {
        const auto now = std::chrono::system_clock::now();
        const auto t = std::chrono::system_clock::to_time_t(now);
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
        std::tm local{};
#if defined(_WIN32)
        localtime_s(&local, &t);
#else
        localtime_r(&t, &local);
#endif
        char stamp[32];
        std::strftime(stamp, sizeof stamp, "%Y-%m-%dT%H:%M:%S", &local);
        char zone[8];
        std::strftime(zone, sizeof zone, "%z", &local);
        std::fprintf(stderr, "%s.%03d%s %s %s\n", stamp, static_cast<int>(ms), zone,
                     std::string(level_name(event.level)).c_str(), format_event(event).c_str());
        std::fflush(stderr);
    }
};

} // namespace

std::vector<std::string> merge_environment(const std::vector<std::string>& current,
                                           const std::vector<std::string>& extra)
{
    const auto name_of = [](const std::string& entry) {
        auto name = entry.substr(0, entry.find('=', 1));
#if defined(_WIN32)
        for (auto& ch : name) {
            ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        }
#endif
        return name;
    };
    std::set<std::string> replaced;
    for (const auto& e : extra) {
        replaced.insert(name_of(e));
    }
    std::vector<std::string> out;
    for (const auto& e : current) {
        if (replaced.count(name_of(e)) == 0) {
            out.push_back(e);
        }
    }
    out.insert(out.end(), extra.begin(), extra.end());
    return out;
}

std::unique_ptr<LogSink> make_console_sink()
{
    return std::make_unique<ConsoleSink>();
}

Clock& system_clock()
{
    static SystemClock clock;
    return clock;
}

std::string read_all_stdin()
{
    return std::string(std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>());
}

void sleep_until_unix(std::int64_t unix_time)
{
    std::this_thread::sleep_until(std::chrono::system_clock::time_point(std::chrono::seconds(unix_time)));
}

void wipe(IniDocument& document)
{
    for (auto& section : document.sections) {
        for (auto& entry : section.entries) {
            secure_zero(entry.value.data(), entry.value.size());
            entry.value.clear();
        }
    }
}

} // namespace wolng
