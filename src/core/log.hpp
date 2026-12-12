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

#pragma once

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace wolng {

enum class Level : std::uint8_t { debug, info, warn, error };

std::string_view level_name(Level level);
std::optional<Level> parse_level(std::string_view text);

struct Field {
    std::string key;
    std::string value;

    bool operator==(const Field&) const = default;
};

struct Event {
    std::string name;
    Level level = Level::info;
    std::vector<Field> fields;

    Event& add(std::string key, std::string value);
    const std::string* find(std::string_view key) const;
};

// Windows event ID of an event name (LOG-4); 0 for unknown names.
std::uint32_t event_id(std::string_view name);

// LOG-4 level of a "discarded" event by reason.
Level discard_level(std::string_view reason);

// "name key=value ..."; values with spaces, quotes or '=' are quoted.
std::string format_event(const Event& event);

class LogSink {
public:
    virtual ~LogSink() = default;
    virtual void write(const Event& event) = 0;
};

// Filters by level and serializes writes from several threads.
class Logger {
public:
    explicit Logger(LogSink& sink, Level level = Level::info);

    void set_level(Level level);
    Level level() const;
    bool enabled(Level level) const;
    void write(const Event& event);

private:
    LogSink* sink_;
    Level level_;
    mutable std::mutex mutex_;
};

} // namespace wolng
