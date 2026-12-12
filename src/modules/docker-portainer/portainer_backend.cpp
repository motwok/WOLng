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

#include "modules/docker-portainer/portainer_backend.hpp"

#include "core/text.hpp"

#include <nlohmann/json.hpp>
#include <yaml-cpp/yaml.h>

#include <algorithm>

namespace wolng {

namespace {

using json = nlohmann::json;

constexpr const char* mac_label = "de.mo2000.wolng.stack.mac";

int int_of(const json& j, const char* key)
{
    const auto it = j.is_object() ? j.find(key) : j.end();
    return it != j.end() && it->is_number_integer() ? it->get<int>() : 0;
}

std::string text_of(const json& j, const char* key)
{
    const auto it = j.is_object() ? j.find(key) : j.end();
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

bool is_object_at(const json& j, const char* key)
{
    return j.is_object() && j.contains(key) && j[key].is_object();
}

std::string env_of(const json& j)
{
    return j.is_object() && j.contains("Env") && j["Env"].is_array() ? j["Env"].dump() : "[]";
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

std::string machine_id(const PortainerStack& s)
{
    return std::to_string(s.endpoint) + "/" + s.name;
}

bool ok(const PortainerResponse& r)
{
    return r.status >= 200 && r.status < 300;
}

std::string stack_path(const PortainerStack& s, std::string_view action = {})
{
    return "/api/stacks/" + std::to_string(s.id) + std::string(action) + "?endpointId=" + std::to_string(s.endpoint);
}

} // namespace

std::optional<bool> portainer_version_ok(std::string_view version)
{
    const auto parts = split(trim(version), '.');
    if (parts.size() < 2) {
        return std::nullopt;
    }
    const auto major = parse_uint(parts[0], 1000);
    const auto minor = parse_uint(parts[1], 1000);
    if (!major || !minor) {
        return std::nullopt;
    }
    return std::make_pair(*major, *minor) >= std::make_pair<std::uint64_t, std::uint64_t>(2, 19);
}

Expected<std::vector<PortainerStack>> parse_stacks(std::string_view text)
{
    const auto j = json::parse(text, nullptr, false);
    if (!j.is_array()) {
        return make_error("err_portainer_response", {"/api/stacks"});
    }
    std::vector<PortainerStack> out;
    for (const auto& s : j) {
        if (int_of(s, "Type") != 2) {
            continue;
        }
        PortainerStack p;
        p.id = int_of(s, "Id");
        p.endpoint = int_of(s, "EndpointId");
        p.name = text_of(s, "Name");
        p.status = int_of(s, "Status");
        p.git = is_object_at(s, "GitConfig");
        p.env = env_of(s);
        if (p.id > 0 && !p.name.empty()) {
            out.push_back(std::move(p));
        }
    }
    return out;
}

Expected<std::vector<Mac>> stack_file_macs(std::string_view text)
{
    std::vector<Mac> out;
    try {
        const auto doc = YAML::Load(std::string(text));
        const auto services = doc["services"];
        if (!services.IsDefined() || !services.IsMap()) {
            return out;
        }
        for (const auto& service : services) {
            if (!service.second.IsMap()) {
                continue;
            }
            const auto labels = service.second["labels"];
            if (!labels.IsDefined()) {
                continue;
            }
            if (labels.IsMap()) {
                const auto value = labels[mac_label];
                if (value.IsDefined() && value.IsScalar()) {
                    add_macs(out, value.as<std::string>());
                }
            } else if (labels.IsSequence()) {
                const std::string prefix = std::string(mac_label) + "=";
                for (const auto& entry : labels) {
                    const auto line = entry.IsScalar() ? entry.as<std::string>() : std::string();
                    if (starts_with(line, prefix)) {
                        add_macs(out, std::string_view(line).substr(prefix.size()));
                    }
                }
            }
        }
    } catch (const YAML::Exception& e) {
        return make_error("err_portainer_yaml", {e.what()});
    }
    return out;
}

Error portainer_error(const PortainerResponse& r)
{
    if (r.status == 401) {
        return make_error("err_portainer_auth");
    }
    const auto j = json::parse(r.body, nullptr, false);
    const auto message = text_of(j, "message");
    return make_error("err_portainer", {std::to_string(r.status), message.empty() ? first_line(r.body) : message});
}

PortainerBackend::PortainerBackend(std::shared_ptr<PortainerTransport> transport, std::string key_name)
    : transport_(std::move(transport)), key_name_(std::move(key_name))
{
}

Expected<PortainerResponse> PortainerBackend::call(std::string_view method, const std::string& path,
                                                   const std::string& body)
{
    if (!transport_) {
        return make_error("err_portainer_key", {key_name_});
    }
    auto r = transport_->request(method, path, body);
    if (r && !ok(*r)) {
        return portainer_error(*r);
    }
    return r;
}

Expected<std::vector<PortainerStack>> PortainerBackend::stacks()
{
    const auto version = call("GET", "/api/system/version");
    if (!version) {
        return version.error();
    }
    const auto v = json::parse(version->body, nullptr, false);
    const auto server = text_of(v, "ServerVersion");
    const auto supported = portainer_version_ok(server);
    if (!supported) {
        return make_error("err_portainer_response", {"/api/system/version"});
    }
    if (!*supported) {
        return make_error("err_portainer_version", {server, "2.19"});
    }
    const auto listed = call("GET", "/api/stacks");
    if (!listed) {
        return listed.error();
    }
    return parse_stacks(listed->body);
}

Expected<std::vector<Machine>> PortainerBackend::list()
{
    auto all = stacks();
    if (!all) {
        return all.error();
    }
    std::vector<Machine> out;
    std::map<std::string, PortainerStack> known;
    for (auto& s : *all) {
        const auto file = call("GET", "/api/stacks/" + std::to_string(s.id) + "/file");
        if (!file) {
            return file.error();
        }
        const auto j = json::parse(file->body, nullptr, false);
        const auto content = text_of(j, "StackFileContent");
        // Variables are not replaced; a file that is no YAML gives no MACs (PORT-3).
        auto macs = stack_file_macs(content);
        const auto id = machine_id(s);
        if (macs && !macs->empty()) {
            out.push_back(Machine{id, s.name, std::move(*macs)});
        }
        known[id] = std::move(s);
    }
    std::lock_guard lock(mutex_);
    known_ = std::move(known);
    return out;
}

Expected<PortainerStack> PortainerBackend::find(const Machine& machine)
{
    for (int pass = 0; pass < 2; ++pass) {
        {
            std::lock_guard lock(mutex_);
            const auto it = known_.find(machine.id);
            if (it != known_.end()) {
                return it->second;
            }
        }
        if (pass == 0) {
            const auto loaded = list();
            if (!loaded) {
                return loaded.error();
            }
        }
    }
    return make_error("err_portainer_missing", {machine.id});
}

Outcome PortainerBackend::perform(const Machine& machine, Action action)
{
    const auto stack = find(machine);
    if (!stack) {
        return Outcome::failed(stack.error());
    }
    const auto current = call("GET", "/api/stacks/" + std::to_string(stack->id));
    if (!current) {
        return Outcome::failed(current.error());
    }
    const auto j = json::parse(current->body, nullptr, false);
    const bool running = int_of(j, "Status") == 1;
    const auto post = [&](std::string_view what) { return call("POST", stack_path(*stack, what)); };
    Expected<PortainerResponse> r = PortainerResponse{};
    switch (action) {
    case Action::start:
        if (running) {
            return Outcome::unchanged("running");
        }
        r = post("/start");
        break;
    case Action::restart:
        if (!running) {
            return Outcome::unchanged("stopped");
        }
        r = post("/stop");
        if (r) {
            r = post("/start");
        }
        break;
    case Action::update: {
        // UPD-4: no state check.
        const auto env = env_of(j);
        if (is_object_at(j, "GitConfig")) {
            r = call("PUT", stack_path(*stack, "/git/redeploy"),
                     R"({"pullImage":true,"prune":false,"env":)" + env + "}");
            break;
        }
        const auto file = call("GET", "/api/stacks/" + std::to_string(stack->id) + "/file");
        if (!file) {
            return Outcome::failed(file.error());
        }
        const auto f = json::parse(file->body, nullptr, false);
        const auto content = text_of(f, "StackFileContent");
        json body{{"stackFileContent", content}, {"env", json::parse(env)}, {"prune", false}, {"pullImage", true}};
        r = call("PUT", stack_path(*stack), body.dump());
        break;
    }
    default: // shutdown, shutdown_now
        if (!running) {
            return Outcome::unchanged("stopped");
        }
        r = post("/stop");
        break;
    }
    if (!r) {
        return Outcome::failed(r.error());
    }
    return Outcome{};
}

Expected<std::string> PortainerBackend::state(const Machine& machine)
{
    const auto stack = find(machine);
    if (!stack) {
        return stack.error();
    }
    const auto current = call("GET", "/api/stacks/" + std::to_string(stack->id));
    if (!current) {
        return current.error();
    }
    const auto j = json::parse(current->body, nullptr, false);
    return std::string(int_of(j, "Status") == 1 ? "running" : "stopped");
}

bool PortainerBackend::supports(const Machine&, Action action) const
{
    return action != Action::stop && action != Action::reset;
}

} // namespace wolng
