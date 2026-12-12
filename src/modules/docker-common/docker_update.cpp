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

// Action update of a container (UPD-2): pull, compare, recreate with the old configuration.
#include "modules/docker-common/docker_backend.hpp"

#include "core/text.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>

namespace wolng {

namespace {

using json = nlohmann::json;

const json& member(const json& object, const char* key)
{
    static const json null_value;
    if (!object.is_object()) {
        return null_value;
    }
    const auto it = object.find(key);
    return it == object.end() ? null_value : *it;
}

std::string text_of(const json& object, const char* key)
{
    const auto& v = member(object, key);
    return v.is_string() ? v.get<std::string>() : std::string();
}

// Removes from a container setting what equals the default of the old image (UPD-2 step 4).
void drop_defaults(json& config, const json& defaults)
{
    for (const char* key : {"Cmd", "Entrypoint", "WorkingDir", "User", "Healthcheck", "StopSignal"}) {
        if (config.contains(key) && defaults.contains(key) && config[key] == defaults[key]) {
            config.erase(key);
        }
    }
    if (member(config, "Env").is_array() && member(defaults, "Env").is_array()) {
        json kept = json::array();
        for (const auto& e : config["Env"]) {
            if (std::find(defaults["Env"].begin(), defaults["Env"].end(), e) == defaults["Env"].end()) {
                kept.push_back(e);
            }
        }
        config["Env"] = kept;
    }
    for (const char* key : {"Labels", "ExposedPorts", "Volumes"}) {
        if (!member(config, key).is_object() || !member(defaults, key).is_object()) {
            continue;
        }
        for (const auto& [name, value] : defaults[key].items()) {
            const auto it = config[key].find(name);
            if (it != config[key].end() && *it == value) {
                config[key].erase(it);
            }
        }
    }
}

// The settings of a network endpoint that create and connect take over.
json endpoint(const json& network, const std::string& short_id)
{
    json out = json::object();
    for (const char* key : {"IPAMConfig", "Links", "DriverOpts", "MacAddress"}) {
        const auto& v = member(network, key);
        if (!v.is_null() && v != json::object() && v != "") {
            out[key] = v;
        }
    }
    const auto& aliases = member(network, "Aliases");
    if (aliases.is_array()) {
        json kept = json::array();
        for (const auto& a : aliases) {
            if (a != short_id) {
                kept.push_back(a);
            }
        }
        if (!kept.empty()) {
            out["Aliases"] = kept;
        }
    }
    return out;
}

} // namespace

std::string pull_reference(const std::string& reference)
{
    const auto name = reference.substr(reference.rfind('/') == std::string::npos ? 0 : reference.rfind('/') + 1);
    return name.find(':') == std::string::npos ? reference + ":latest" : reference;
}

std::string url_component(std::string_view text)
{
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    for (const unsigned char ch : text) {
        if (std::isalnum(ch) != 0 || ch == '-' || ch == '.' || ch == '_' || ch == '~') {
            out.push_back(static_cast<char>(ch));
        } else {
            out += '%';
            out += hex[ch >> 4];
            out += hex[ch & 15];
        }
    }
    return out;
}

std::optional<std::string> pull_error(std::string_view stream)
{
    for (const auto& line : split(stream, '\n')) {
        const auto j = json::parse(line, nullptr, false);
        const auto error = text_of(j, "error");
        if (!error.empty()) {
            return error;
        }
    }
    return std::nullopt;
}

Expected<ContainerInfo> parse_inspect(std::string_view text)
{
    const auto j = json::parse(text, nullptr, false);
    const auto& config = member(j, "Config");
    ContainerInfo info;
    info.id = text_of(j, "Id");
    info.name = text_of(j, "Name");
    if (!info.name.empty() && info.name.front() == '/') {
        info.name.erase(0, 1);
    }
    info.image_id = text_of(j, "Image");
    info.reference = text_of(config, "Image");
    info.running = member(member(j, "State"), "Running") == true;
    info.compose = !text_of(member(config, "Labels"), "com.docker.compose.project").empty();
    if (info.id.empty() || info.name.empty() || info.image_id.empty() || info.reference.empty()) {
        return make_error("err_docker_response", {"/containers/json"});
    }
    return info;
}

Expected<RecreatePlan> recreate_plan(std::string_view container_json, std::string_view old_image_json,
                                     const std::string& reference)
{
    const auto container = json::parse(container_json, nullptr, false);
    const auto image = json::parse(old_image_json, nullptr, false);
    if (!member(container, "Config").is_object() || !member(container, "HostConfig").is_object() ||
        !image.is_object()) {
        return make_error("err_docker_response", {"/json"});
    }
    auto config = container["Config"];
    drop_defaults(config, member(image, "Config"));
    config["Image"] = reference;
    const auto short_id = text_of(container, "Id").substr(0, 12);
    if (text_of(config, "Hostname") == short_id) {
        config.erase("Hostname");
    }
    const auto& host = container["HostConfig"];
    RecreatePlan plan;
    const auto mode = text_of(host, "NetworkMode");
    const auto& networks = member(member(container, "NetworkSettings"), "Networks");
    json body = config;
    body["HostConfig"] = host;
    if (mode != "host" && mode != "none" && mode.rfind("container:", 0) != 0 && networks.is_object() &&
        !networks.empty()) {
        auto first = mode == "default" || mode.empty() ? std::string("bridge") : mode;
        if (!networks.contains(first)) {
            first = networks.begin().key();
        }
        const auto ep = endpoint(networks[first], short_id);
        // API 1.43 takes the MAC of the first network from Config (DK-2).
        if (text_of(config, "MacAddress").empty() && ep.contains("MacAddress")) {
            body["MacAddress"] = ep["MacAddress"];
        }
        body["NetworkingConfig"]["EndpointsConfig"][first] = ep;
        for (const auto& [name, value] : networks.items()) {
            if (name != first) {
                plan.connect.emplace_back(name, endpoint(value, short_id).dump());
            }
        }
    }
    plan.create_body = body.dump();
    return plan;
}

Outcome DockerBackend::update(const std::string& prefix, const std::string& id)
{
    const auto failed = [](const Expected<HttpResponse>& r) {
        return Outcome::failed(r ? docker_error(*r) : r.error());
    };
    const auto inspected = api_.request("GET", prefix + "/containers/" + id + "/json");
    if (!inspected || inspected->status != 200) {
        return failed(inspected);
    }
    const auto info = parse_inspect(inspected->body);
    if (!info) {
        return Outcome::failed(info.error());
    }
    if (info->compose) {
        return Outcome::failed(make_error("err_docker_compose_managed", {info->name}), "compose_managed");
    }
    if (info->reference.find("@sha256:") != std::string::npos || info->reference.rfind("sha256:", 0) == 0) {
        return Outcome::unchanged("pinned");
    }
    const auto reference = pull_reference(info->reference);
    const auto pulled = api_.request("POST", prefix + "/images/create?fromImage=" + url_component(reference));
    if (!pulled || pulled->status != 200) {
        return failed(pulled);
    }
    if (const auto e = pull_error(pulled->body)) {
        return Outcome::failed(make_error("err_docker_pull", {reference, *e}));
    }
    const auto fresh = api_.request("GET", prefix + "/images/" + reference + "/json");
    if (!fresh || fresh->status != 200) {
        return failed(fresh);
    }
    if (text_of(json::parse(fresh->body, nullptr, false), "Id") == info->image_id) {
        return Outcome::unchanged("up_to_date");
    }
    const auto old_image = api_.request("GET", prefix + "/images/" + info->image_id + "/json");
    if (!old_image || old_image->status != 200) {
        return failed(old_image);
    }
    const auto plan = recreate_plan(inspected->body, old_image->body, info->reference);
    if (!plan) {
        return Outcome::failed(plan.error());
    }
    const auto post = [&](const std::string& path, const std::string& body = {}) {
        return api_.request("POST", prefix + path, body);
    };
    const auto ok = [](const Expected<HttpResponse>& r, std::initializer_list<int> statuses) {
        return r && std::find(statuses.begin(), statuses.end(), r->status) != statuses.end();
    };
    if (info->running) {
        const auto stopped = post("/containers/" + info->id + "/stop");
        if (!ok(stopped, {204, 304})) {
            return failed(stopped);
        }
    }
    const auto renamed = post("/containers/" + info->id + "/rename?name=" + url_component(info->name + "-wolng-old"));
    if (!ok(renamed, {204})) {
        if (info->running) {
            static_cast<void>(post("/containers/" + info->id + "/start"));
        }
        return failed(renamed);
    }
    std::string created_id;
    const auto rollback = [&](const Expected<HttpResponse>& r) {
        if (!created_id.empty()) {
            static_cast<void>(api_.request("DELETE", prefix + "/containers/" + created_id + "?force=1"));
        }
        static_cast<void>(post("/containers/" + info->id + "/rename?name=" + url_component(info->name)));
        if (info->running) {
            static_cast<void>(post("/containers/" + info->id + "/start"));
        }
        return failed(r);
    };
    const auto created = post("/containers/create?name=" + url_component(info->name), plan->create_body);
    if (!ok(created, {201})) {
        return rollback(created);
    }
    created_id = text_of(json::parse(created->body, nullptr, false), "Id");
    if (created_id.empty()) {
        return rollback(make_error("err_docker_response", {"/containers/create"}));
    }
    for (const auto& [network, ep] : plan->connect) {
        const auto body = R"({"Container":")" + created_id + R"(","EndpointConfig":)" + ep + "}";
        const auto connected = post("/networks/" + url_component(network) + "/connect", body);
        if (!ok(connected, {200})) {
            return rollback(connected);
        }
    }
    if (info->running) {
        const auto started = post("/containers/" + created_id + "/start");
        if (!ok(started, {204})) {
            return rollback(started);
        }
    }
    // The old container goes; its volumes stay. A failure here leaves it stopped under the -wolng-old name.
    static_cast<void>(api_.request("DELETE", prefix + "/containers/" + info->id));
    return Outcome{};
}

} // namespace wolng
