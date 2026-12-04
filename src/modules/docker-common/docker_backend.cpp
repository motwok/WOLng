// SPDX-License-Identifier: AGPL-3.0-or-later
#include "modules/docker-common/docker_backend.hpp"

#include "core/text.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <map>
#include <set>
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
            for (const auto& dep : split(text_field(*labels, "com.docker.compose.depends_on"), ',')) {
                const auto service = std::string(trim(dep.substr(0, dep.find(':'))));
                if (!service.empty()) {
                    c.depends_on.push_back(service);
                }
            }
            add_macs(c.label_macs, text_field(*labels, "de.mo2000.wolng.mac"));
            add_macs(c.stack_macs, text_field(*labels, "de.mo2000.wolng.stack.mac"));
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

std::vector<Machine> docker_machines(const std::vector<DockerContainer>& containers, bool compose)
{
    std::vector<Machine> out;
    if (!compose) {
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
    std::map<std::string, std::vector<Mac>> stacks;
    for (const auto& c : containers) {
        if (c.project.empty() || c.stack_macs.empty()) {
            continue;
        }
        auto& macs = stacks[c.project];
        for (const auto& mac : c.stack_macs) {
            if (std::find(macs.begin(), macs.end(), mac) == macs.end()) {
                macs.push_back(mac);
            }
        }
    }
    for (auto& [project, macs] : stacks) {
        out.push_back(Machine{project, project, std::move(macs)});
    }
    return out;
}

std::vector<DockerContainer> stack_order(std::vector<DockerContainer> containers)
{
    std::map<std::string, std::set<std::string>> deps;
    for (const auto& c : containers) {
        deps[c.service];
    }
    for (const auto& c : containers) {
        for (const auto& d : c.depends_on) {
            if (deps.count(d) != 0 && d != c.service) {
                deps[c.service].insert(d);
            }
        }
    }
    std::map<std::string, std::size_t> rank;
    while (rank.size() < deps.size()) {
        // Services whose dependencies are placed; on a cycle the first remaining one by name.
        std::string next;
        for (const auto& [service, needs] : deps) {
            if (rank.count(service) != 0) {
                continue;
            }
            if (next.empty()) {
                next = service;
            }
            if (std::all_of(needs.begin(), needs.end(), [&](const std::string& d) { return rank.count(d) != 0; })) {
                next = service;
                break;
            }
        }
        rank[next] = rank.size();
    }
    std::sort(containers.begin(), containers.end(), [&](const DockerContainer& a, const DockerContainer& b) {
        return std::make_pair(rank[a.service], a.name) < std::make_pair(rank[b.service], b.name);
    });
    return containers;
}

DockerBackend::DockerBackend(std::shared_ptr<DockerTransport> transport, bool compose)
    : transport_(std::move(transport)), compose_(compose)
{
}

Expected<std::string> DockerBackend::prefix(bool refresh)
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
        return make_error("err_docker", {std::to_string(r->status), message_of(*r)});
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

Expected<std::vector<DockerContainer>> DockerBackend::containers(const std::string& prefix)
{
    auto r = transport_->request("GET", prefix + "/containers/json?all=1");
    if (!r) {
        return r.error();
    }
    if (r->status != 200) {
        return make_error("err_docker", {std::to_string(r->status), message_of(*r)});
    }
    return parse_containers(r->body);
}

Expected<std::vector<Machine>> DockerBackend::list()
{
    const auto p = prefix(true);
    if (!p) {
        return p.error();
    }
    auto c = containers(*p);
    if (!c) {
        return c.error();
    }
    return docker_machines(*c, compose_);
}

Outcome DockerBackend::post(const std::string& prefix, const DockerContainer& c, Action action)
{
    auto r = transport_->request("POST", prefix + "/containers/" + c.id + action_path(action));
    if (!r) {
        return Outcome::failed(r.error());
    }
    if (r->status == 204) {
        return Outcome{};
    }
    if (r->status == 304) {
        return Outcome::unchanged(c.state);
    }
    return Outcome::failed(make_error("err_docker", {std::to_string(r->status), message_of(*r)}));
}

Outcome DockerBackend::perform(const Machine& machine, Action action)
{
    const auto prefixed = prefix(false);
    if (!prefixed) {
        return Outcome::failed(prefixed.error());
    }
    const auto& p = *prefixed;
    auto all = containers(p);
    if (!all) {
        return Outcome::failed(all.error());
    }
    if (compose_) {
        std::vector<DockerContainer> stack;
        std::copy_if(all->begin(), all->end(), std::back_inserter(stack),
                     [&](const DockerContainer& c) { return c.project == machine.id; });
        return perform_stack(p, std::move(stack), action);
    }
    const auto it =
        std::find_if(all->begin(), all->end(), [&](const DockerContainer& c) { return c.name == machine.id; });
    if (it == all->end()) {
        return Outcome::failed(make_error("err_docker_missing", {machine.id}));
    }
    if (!allowed_when(it->running(), action)) {
        return Outcome::unchanged(it->state);
    }
    return post(p, *it, action);
}

Outcome DockerBackend::perform_stack(const std::string& prefix, std::vector<DockerContainer> stack, Action action)
{
    if (stack.empty()) {
        return Outcome::failed(make_error("err_docker_missing", {"-"}));
    }
    const auto running = static_cast<std::size_t>(
        std::count_if(stack.begin(), stack.end(), [](const DockerContainer& c) { return c.running(); }));
    if (action == Action::start ? running == stack.size() : running == 0) {
        return Outcome::unchanged(running == 0 ? "exited" : "running");
    }
    stack = stack_order(std::move(stack));
    const bool forward = action == Action::start || action == Action::reset || action == Action::restart;
    if (!forward) {
        std::reverse(stack.begin(), stack.end());
    }
    std::vector<std::string> failed;
    std::optional<Error> first;
    for (const auto& c : stack) {
        const bool wanted = action == Action::start
                                ? !c.running()
                                : (action == Action::reset || action == Action::restart || c.running());
        if (!wanted) {
            continue;
        }
        const auto o = post(prefix, c, action);
        if (o.kind == Outcome::Kind::failed) {
            failed.push_back(c.name);
            if (!first) {
                first = o.error;
            }
        }
    }
    if (!failed.empty()) {
        return Outcome::failed(make_error("err_docker_stack", {join(failed, ", "), join(first->args, " ")}));
    }
    return Outcome{};
}

Expected<std::string> DockerBackend::state(const Machine& machine)
{
    const auto p = prefix(false);
    if (!p) {
        return p.error();
    }
    auto all = containers(*p);
    if (!all) {
        return all.error();
    }
    std::size_t total = 0;
    std::size_t running = 0;
    for (const auto& c : *all) {
        if (compose_ ? c.project == machine.id : c.name == machine.id) {
            if (!compose_) {
                return c.state;
            }
            ++total;
            running += c.running() ? 1 : 0;
        }
    }
    if (total == 0) {
        return make_error("err_docker_missing", {machine.id});
    }
    return running == 0 ? std::string("exited")
                        : "running (" + std::to_string(running) + "/" + std::to_string(total) + ")";
}

} // namespace wolng
