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

#include "modules/docker-compose/compose_backend.hpp"

#include "core/text.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <set>

namespace wolng {

namespace {

using json = nlohmann::json;
namespace fs = std::filesystem;

fs::path to_path(const std::string& utf8)
{
    return fs::path(std::u8string(utf8.begin(), utf8.end()));
}

std::string from_path(const fs::path& path)
{
    const auto s = path.u8string();
    return std::string(s.begin(), s.end());
}

bool has_compose_file(const fs::path& directory)
{
    static constexpr const char* names[] = {"compose.yaml", "compose.yml", "docker-compose.yaml", "docker-compose.yml"};
    std::error_code ec;
    return std::any_of(std::begin(names), std::end(names),
                       [&](const char* name) { return fs::is_regular_file(directory / name, ec); });
}

std::optional<Error> process_error(const std::string& program, const ProcessResult& r)
{
    if (r.start_error) {
        return r.start_error;
    }
    if (r.timed_out) {
        return make_error("err_process_timeout", {program});
    }
    if (r.exit_code != 0) {
        return make_error("err_process_exit", {program, std::to_string(r.exit_code), first_line(r.err)});
    }
    return std::nullopt;
}

void add_macs(std::vector<Mac>& into, std::string_view list)
{
    for (const auto& part : split(list, ',')) {
        const auto mac = parse_mac(trim(part));
        if (mac && is_usable_mac(*mac) && std::find(into.begin(), into.end(), *mac) == into.end()) {
            into.push_back(*mac);
        }
    }
}

std::vector<std::string> action_command(Action action)
{
    switch (action) {
    case Action::start:
        return {"up", "-d"};
    case Action::stop:
        return {"kill"};
    case Action::reset:
        return {"restart", "--timeout", "0"};
    case Action::restart:
        return {"restart"};
    default: // shutdown, shutdown_now
        return {"stop"};
    }
}

} // namespace

Expected<ComposeProject> parse_compose_config(std::string_view text, const std::string& directory)
{
    const auto body = json::parse(text, nullptr, false);
    const auto bad = [&] { return make_error("err_compose_response", {directory}); };
    if (!body.is_object() || !body.contains("name") || !body["name"].is_string() ||
        body["name"].get<std::string>().empty()) {
        return bad();
    }
    ComposeProject p;
    p.name = body["name"].get<std::string>();
    p.directory = directory;
    const auto services = body.find("services");
    if (services == body.end() || !services->is_object()) {
        return bad();
    }
    for (const auto& [service, value] : services->items()) {
        p.services.push_back(service);
        if (!value.is_object()) {
            continue;
        }
        const auto labels = value.find("labels");
        if (labels == value.end()) {
            continue;
        }
        if (labels->is_object()) {
            const auto mac = labels->find("de.mo2000.wolng.stack.mac");
            if (mac != labels->end() && mac->is_string()) {
                add_macs(p.macs, mac->get<std::string>());
            }
        } else if (labels->is_array()) {
            for (const auto& entry : *labels) {
                const auto text_entry = entry.is_string() ? entry.get<std::string>() : std::string();
                const std::string key = "de.mo2000.wolng.stack.mac=";
                if (text_entry.rfind(key, 0) == 0) {
                    add_macs(p.macs, std::string_view(text_entry).substr(key.size()));
                }
            }
        }
    }
    return p;
}

std::optional<bool> compose_version_ok(std::string_view text)
{
    text = trim(text);
    if (!text.empty() && (text.front() == 'v' || text.front() == 'V')) {
        text.remove_prefix(1);
    }
    const auto parts = split(text, '.');
    if (parts.size() < 2) {
        return std::nullopt;
    }
    const auto major = parse_uint(parts[0], 1000);
    const auto minor = parse_uint(std::string_view(parts[1]).substr(0, parts[1].find_first_not_of("0123456789")), 1000);
    if (!major || !minor) {
        return std::nullopt;
    }
    return std::make_pair(*major, *minor) >= std::make_pair<std::uint64_t, std::uint64_t>(2, 20);
}

bool wildcard_match(std::string_view pattern, std::string_view name)
{
    const auto same = [](char a, char b) {
#if defined(_WIN32)
        return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
#else
        return a == b;
#endif
    };
    std::size_t p = 0;
    std::size_t n = 0;
    std::size_t star = std::string_view::npos;
    std::size_t resume = 0;
    while (n < name.size()) {
        if (p < pattern.size() && (pattern[p] == '?' || (pattern[p] != '*' && same(pattern[p], name[n])))) {
            ++p;
            ++n;
        } else if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            resume = n;
        } else if (star != std::string_view::npos) {
            p = star + 1;
            n = ++resume;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') {
        ++p;
    }
    return p == pattern.size();
}

Expected<std::vector<std::string>> stack_directories(const std::string& pattern)
{
    auto text = pattern;
    while (text.size() > 1 && (text.back() == '/' || text.back() == static_cast<char>(fs::path::preferred_separator))) {
        text.pop_back();
    }
    const auto path = to_path(text);
    const auto last = from_path(path.filename());
    if (from_path(path.parent_path()).find_first_of("*?") != std::string::npos) {
        return make_error("err_compose_pattern", {pattern});
    }
    std::vector<std::string> out;
    if (last.find_first_of("*?") == std::string::npos) {
        if (has_compose_file(path)) {
            out.push_back(text);
        }
        return out;
    }
    std::error_code ec;
    for (fs::directory_iterator it(path.parent_path(), ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_directory(ec) && wildcard_match(last, from_path(it->path().filename())) &&
            has_compose_file(it->path())) {
            out.push_back(from_path(it->path()));
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

ComposeBackend::ComposeBackend(std::shared_ptr<DockerTransport> transport, std::shared_ptr<ComposeCli> cli,
                               std::vector<std::string> stacks, std::chrono::seconds timeout,
                               std::chrono::seconds update_timeout, ComposeReport report)
    : api_(std::move(transport)), cli_(std::move(cli)), stacks_(std::move(stacks)), timeout_(timeout),
      update_timeout_(update_timeout), report_(std::move(report))
{
}

std::optional<Error> ComposeBackend::check_cli()
{
    const auto r = cli_->run({"version", "--short"}, timeout_);
    if (auto e = process_error(cli_->program(), r)) {
        return e;
    }
    if (!compose_version_ok(r.out).value_or(false)) {
        return make_error("err_compose_version", {first_line(r.out), "2.20"});
    }
    return std::nullopt;
}

void ComposeBackend::invalid(const std::string& directory, const Error& error)
{
    report_(directory, error);
}

Expected<std::vector<ComposeProject>> ComposeBackend::scan()
{
    if (auto e = check_cli()) {
        return *e;
    }
    const auto prefix = api_.prefix(true);
    if (!prefix) {
        return prefix.error();
    }
    const auto all = api_.containers(*prefix);
    if (!all) {
        return all.error();
    }
    std::vector<std::string> directories;
    std::set<std::string> seen;
    for (const auto& pattern : stacks_) {
        const auto found = stack_directories(pattern);
        if (!found) {
            invalid(pattern, found.error());
            continue;
        }
        for (const auto& d : *found) {
            if (seen.insert(d).second) {
                directories.push_back(d);
            }
        }
    }
    std::set<std::string> labeled;
    for (const auto& c : *all) {
        if (!c.project.empty() && !c.working_dir.empty()) {
            labeled.insert(c.working_dir);
        }
    }
    for (const auto& d : labeled) {
        if (seen.insert(d).second) {
            directories.push_back(d);
        }
    }
    std::map<std::string, ComposeProject> projects;
    std::vector<ComposeProject> out;
    for (const auto& d : directories) {
        const auto r = cli_->run({"--project-directory", d, "config", "--format", "json"}, timeout_);
        if (auto e = process_error(cli_->program(), r)) {
            invalid(d, *e);
            continue;
        }
        auto project = parse_compose_config(r.out, d);
        if (!project) {
            invalid(d, project.error());
            continue;
        }
        const auto [it, added] = projects.emplace(project->name, *project);
        if (!added) {
            invalid(d, make_error("err_compose_duplicate", {project->name, it->second.directory}));
            continue;
        }
        out.push_back(std::move(*project));
    }
    std::lock_guard lock(mutex_);
    projects_ = std::move(projects);
    return out;
}

Expected<std::vector<Machine>> ComposeBackend::list()
{
    auto projects = scan();
    if (!projects) {
        return projects.error();
    }
    std::vector<Machine> out;
    for (auto& p : *projects) {
        if (!p.macs.empty()) {
            out.push_back(Machine{p.name, p.name, std::move(p.macs)});
        }
    }
    return out;
}

Outcome ComposeBackend::run(const ComposeProject& project, const std::vector<std::string>& command,
                            std::chrono::seconds timeout)
{
    std::vector<std::string> args{"--project-directory", project.directory, "--project-name", project.name};
    args.insert(args.end(), command.begin(), command.end());
    const auto r = cli_->run(args, timeout);
    const auto error = process_error(cli_->program(), r);
    Outcome o = error ? Outcome::failed(*error, r.timed_out ? "timeout" : "") : Outcome{};
    o.out = r.out;
    o.err = r.err;
    return o;
}

Outcome ComposeBackend::perform(const Machine& machine, Action action)
{
    std::optional<ComposeProject> project;
    {
        std::lock_guard lock(mutex_);
        const auto it = projects_.find(machine.id);
        if (it != projects_.end()) {
            project = it->second;
        }
    }
    if (!project) {
        const auto projects = scan();
        if (!projects) {
            return Outcome::failed(projects.error());
        }
        for (const auto& p : *projects) {
            if (p.name == machine.id) {
                project = p;
            }
        }
        if (!project) {
            return Outcome::failed(make_error("err_compose_missing", {machine.id}));
        }
    }
    if (action == Action::update) {
        // UPD-3: pull, then up; no state check.
        auto pulled = run(*project, {"pull"}, update_timeout_);
        if (pulled.kind == Outcome::Kind::failed) {
            return pulled;
        }
        auto up = run(*project, {"up", "-d"}, update_timeout_);
        up.out = pulled.out + up.out;
        up.err = pulled.err + up.err;
        return up;
    }
    const auto prefix = api_.prefix(false);
    if (!prefix) {
        return Outcome::failed(prefix.error());
    }
    const auto all = api_.containers(*prefix);
    if (!all) {
        return Outcome::failed(all.error());
    }
    // COMP-5
    std::set<std::string> running;
    std::size_t containers = 0;
    for (const auto& c : *all) {
        if (c.project == project->name) {
            ++containers;
            if (c.running()) {
                running.insert(c.service);
            }
        }
    }
    if (action == Action::start) {
        if (std::all_of(project->services.begin(), project->services.end(),
                        [&](const std::string& s) { return running.count(s) != 0; })) {
            return Outcome::unchanged("running");
        }
    } else if (running.empty()) {
        return Outcome::unchanged(containers == 0 ? "down" : "exited");
    }
    return run(*project, action_command(action), timeout_);
}

bool ComposeBackend::supports(const Machine&, Action) const
{
    return true;
}

Expected<std::string> ComposeBackend::state(const Machine& machine)
{
    const auto prefix = api_.prefix(false);
    if (!prefix) {
        return prefix.error();
    }
    const auto all = api_.containers(*prefix);
    if (!all) {
        return all.error();
    }
    std::size_t total = 0;
    std::size_t running = 0;
    for (const auto& c : *all) {
        if (c.project == machine.id) {
            ++total;
            running += c.running() ? 1 : 0;
        }
    }
    if (total == 0) {
        return std::string("down");
    }
    return running == 0 ? std::string("exited")
                        : "running (" + std::to_string(running) + "/" + std::to_string(total) + ")";
}

} // namespace wolng
