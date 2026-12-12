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

#include "modules/docker-common/docker_backend.hpp"

#include "core/text.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <utility>

namespace wolng {

namespace {

using json = nlohmann::json;

constexpr std::pair<std::uint64_t, std::uint64_t> wanted_api{1, 43};

std::optional<std::pair<std::uint64_t, std::uint64_t>> parse_api_version(const std::string& text)
{
    const auto parts = split(text, '.');
    if (parts.size() != 2) {
        return std::nullopt;
    }
    const auto major = parse_uint(parts[0], 1000);
    const auto minor = parse_uint(parts[1], 1000);
    if (!major || !minor) {
        return std::nullopt;
    }
    return std::make_pair(*major, *minor);
}

Error bad_response(const std::string& what)
{
    return make_error("err_docker_response", {what});
}

std::string text_field(const json& object, const char* key)
{
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

void add_macs(std::vector<Mac>& into, const std::string& list)
{
    for (const auto& part : split(list, ',')) {
        const auto mac = parse_mac(trim(part));
        if (mac && is_usable_mac(*mac) && std::find(into.begin(), into.end(), *mac) == into.end()) {
            into.push_back(*mac);
        }
    }
}

std::string message_of(const HttpResponse& r)
{
    const auto body = json::parse(r.body, nullptr, false);
    if (body.is_object()) {
        const auto message = text_field(body, "message");
        if (!message.empty()) {
            return message;
        }
    }
    return std::string(trim(r.body));
}

std::string action_path(Action action)
{
    switch (action) {
    case Action::start:
        return "/start";
    case Action::stop:
        return "/kill";
    case Action::reset:
        return "/restart?t=0";
    case Action::restart:
        return "/restart";
    default: // shutdown, shutdown_now: stop timeout of the container
        return "/stop";
    }
}

} // namespace

bool DockerContainer::running() const
{
    return state == "running" || state == "paused" || state == "restarting";
}

Expected<std::string> docker_api_prefix(std::string_view version_json)
{
    const auto body = json::parse(version_json, nullptr, false);
    if (!body.is_object()) {
        return bad_response("/version");
    }
    const auto api_text = text_field(body, "ApiVersion");
    const auto api = parse_api_version(api_text);
    const auto min = parse_api_version(text_field(body, "MinAPIVersion"));
    if (!api || !min) {
        return bad_response("/version");
    }
    const auto use = std::max(*min, wanted_api);
    if (use > *api) {
        return make_error("err_docker_api_old", {api_text, "1.43"});
    }
    return "/v" + std::to_string(use.first) + "." + std::to_string(use.second);
}

Expected<std::vector<DockerContainer>> parse_containers(std::string_view text)
{
    const auto body = json::parse(text, nullptr, false);
    if (!body.is_array()) {
        return bad_response("/containers/json");
    }
    std::vector<DockerContainer> out;
    for (const auto& item : body) {
        if (!item.is_object()) {
            return bad_response("/containers/json");
        }
        DockerContainer c;
        c.id = text_field(item, "Id");
        const auto names = item.find("Names");
        if (names != item.end() && names->is_array() && !names->empty() && names->front().is_string()) {
            c.name = names->front().get<std::string>();
            if (!c.name.empty() && c.name.front() == '/') {
                c.name.erase(0, 1);
            }
        }
        if (c.id.empty() || c.name.empty()) {
            return bad_response("/containers/json");
        }
        c.state = text_field(item, "State");
        const auto labels = item.find("Labels");
        if (labels != item.end() && labels->is_object()) {
            c.project = text_field(*labels, "com.docker.compose.project");
            c.service = text_field(*labels, "com.docker.compose.service");
            c.working_dir = text_field(*labels, "com.docker.compose.project.working_dir");
            add_macs(c.label_macs, text_field(*labels, "de.mo2000.wolng.mac"));
        }
        const auto settings = item.find("NetworkSettings");
        if (settings != item.end() && settings->is_object()) {
            const auto networks = settings->find("Networks");
            if (networks != settings->end() && networks->is_object()) {
                for (const auto& [net, value] : networks->items()) {
                    if (value.is_object()) {
                        add_macs(c.network_macs, text_field(value, "MacAddress"));
                    }
                }
            }
        }
        out.push_back(std::move(c));
    }
    return out;
}

std::vector<Machine> docker_machines(const std::vector<DockerContainer>& containers)
{
    std::vector<Machine> out;
    for (const auto& c : containers) {
        Machine m{c.name, c.name, c.label_macs};
        for (const auto& mac : c.network_macs) {
            if (std::find(m.macs.begin(), m.macs.end(), mac) == m.macs.end()) {
                m.macs.push_back(mac);
            }
        }
        out.push_back(std::move(m));
    }
    return out;
}

Error docker_error(const HttpResponse& response)
{
    return make_error("err_docker", {std::to_string(response.status), message_of(response)});
}

DockerApi::DockerApi(std::shared_ptr<DockerTransport> transport) : transport_(std::move(transport)) {}

Expected<HttpResponse> DockerApi::request(std::string_view method, const std::string& target, const std::string& body)
{
    return transport_->request(method, target, body);
}

Expected<std::string> DockerApi::prefix(bool refresh)
{
    {
        std::lock_guard lock(mutex_);
        if (prefix_ && !refresh) {
            return *prefix_;
        }
    }
    auto r = transport_->request("GET", "/version");
    if (!r) {
        return r.error();
    }
    if (r->status != 200) {
        return docker_error(*r);
    }
    auto p = docker_api_prefix(r->body);
    std::lock_guard lock(mutex_);
    if (p) {
        prefix_ = *p;
    } else {
        prefix_.reset();
    }
    return p;
}

Expected<std::vector<DockerContainer>> DockerApi::containers(const std::string& prefix)
{
    auto r = transport_->request("GET", prefix + "/containers/json?all=1");
    if (!r) {
        return r.error();
    }
    if (r->status != 200) {
        return docker_error(*r);
    }
    return parse_containers(r->body);
}

DockerBackend::DockerBackend(std::shared_ptr<DockerTransport> transport) : api_(std::move(transport)) {}

Expected<std::vector<Machine>> DockerBackend::list()
{
    const auto p = api_.prefix(true);
    if (!p) {
        return p.error();
    }
    auto c = api_.containers(*p);
    if (!c) {
        return c.error();
    }
    {
        std::lock_guard lock(mutex_);
        compose_managed_.clear();
        for (const auto& container : *c) {
            if (!container.project.empty()) {
                compose_managed_.insert(container.name);
            }
        }
    }
    return docker_machines(*c);
}

Outcome DockerBackend::perform(const Machine& machine, Action action)
{
    const auto p = api_.prefix(false);
    if (!p) {
        return Outcome::failed(p.error());
    }
    auto all = api_.containers(*p);
    if (!all) {
        return Outcome::failed(all.error());
    }
    const auto it =
        std::find_if(all->begin(), all->end(), [&](const DockerContainer& c) { return c.name == machine.id; });
    if (it == all->end()) {
        return Outcome::failed(make_error("err_docker_missing", {machine.id}));
    }
    if (action == Action::update) {
        return update(*p, it->id); // no state check (DK-5)
    }
    if (!allowed_when(it->running(), action)) {
        return Outcome::unchanged(it->state);
    }
    auto r = api_.request("POST", *p + "/containers/" + it->id + action_path(action));
    if (!r) {
        return Outcome::failed(r.error());
    }
    if (r->status == 204) {
        return Outcome{};
    }
    if (r->status == 304) {
        return Outcome::unchanged(it->state);
    }
    return Outcome::failed(docker_error(*r));
}

bool DockerBackend::supports(const Machine& machine, Action action) const
{
    std::lock_guard lock(mutex_);
    return action != Action::update || compose_managed_.count(machine.id) == 0;
}

Expected<std::string> DockerBackend::state(const Machine& machine)
{
    const auto p = api_.prefix(false);
    if (!p) {
        return p.error();
    }
    auto all = api_.containers(*p);
    if (!all) {
        return all.error();
    }
    for (const auto& c : *all) {
        if (c.name == machine.id) {
            return c.state;
        }
    }
    return make_error("err_docker_missing", {machine.id});
}

} // namespace wolng
