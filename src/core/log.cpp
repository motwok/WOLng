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

#include "core/log.hpp"

#include <array>

namespace wolng {

namespace {

constexpr std::array<std::string_view, 4> level_names = {"debug", "info", "warn", "error"};

constexpr std::pair<std::string_view, std::uint32_t> event_ids[] = {
    {"started", 1000},
    {"stopped", 1001},
    {"config_invalid", 1100},
    {"config_reloaded", 1101},
    {"not_trusted", 1102},
    {"section_unused", 1103},
    {"listen_failed", 1200},
    {"listen_changed", 1201},
    {"platform_unavailable", 1300},
    {"cache_loaded", 1301},
    {"mac_conflict", 1302},
    {"cache_bad_line", 1303},
    {"stack_invalid", 1304},
    {"module_loaded", 1400},
    {"module_skipped", 1401},
    {"module_dir_insecure", 1402},
    {"executed", 2000},
    {"discarded", 2001},
    {"ambiguous", 2002},
    {"rate_limited", 2003},
    {"state_unchanged", 2004},
    {"command_output", 2005},
    {"action_failed", 2100},
    {"pending_scheduled", 2101},
    {"pending_canceled", 2102},
    {"pending_dropped", 2103},
    {"forwarded", 3000},
    {"forward_failed", 3001},
};

bool needs_quotes(std::string_view value)
{
    if (value.empty()) {
        return true;
    }
    for (char c : value) {
        if (c == ' ' || c == '"' || c == '=' || c == '\t' || c == '\n' || c == '\r') {
            return true;
        }
    }
    return false;
}

std::string quote(std::string_view value)
{
    std::string out = "\"";
    for (char c : value) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            out.push_back(c);
        }
    }
    out.push_back('"');
    return out;
}

} // namespace

std::string_view level_name(Level level)
{
    return level_names[static_cast<std::size_t>(level)];
}

std::optional<Level> parse_level(std::string_view text)
{
    for (std::size_t i = 0; i < level_names.size(); ++i) {
        if (level_names[i] == text) {
            return static_cast<Level>(i);
        }
    }
    return std::nullopt;
}

Event& Event::add(std::string key, std::string value)
{
    fields.push_back({std::move(key), std::move(value)});
    return *this;
}

const std::string* Event::find(std::string_view key) const
{
    for (const auto& f : fields) {
        if (f.key == key) {
            return &f.value;
        }
    }
    return nullptr;
}

std::uint32_t event_id(std::string_view name)
{
    for (const auto& [n, id] : event_ids) {
        if (n == name) {
            return id;
        }
    }
    return 0;
}

Level discard_level(std::string_view reason)
{
    if (reason == "unknown_target" || reason == "duplicate" || reason == "replayed") {
        return Level::debug;
    }
    if (reason == "action_not_supported") {
        return Level::warn;
    }
    return Level::info;
}

std::string format_event(const Event& event)
{
    std::string out = event.name;
    for (const auto& f : event.fields) {
        out += ' ';
        out += f.key;
        out += '=';
        out += needs_quotes(f.value) ? quote(f.value) : f.value;
    }
    return out;
}

Logger::Logger(LogSink& sink, Level level) : sink_(&sink), level_(level) {}

void Logger::set_level(Level level)
{
    std::lock_guard lock(mutex_);
    level_ = level;
}

Level Logger::level() const
{
    std::lock_guard lock(mutex_);
    return level_;
}

bool Logger::enabled(Level level) const
{
    return level >= this->level();
}

void Logger::write(const Event& event)
{
    std::lock_guard lock(mutex_);
    if (event.level >= level_) {
        sink_->write(event);
    }
}

} // namespace wolng
