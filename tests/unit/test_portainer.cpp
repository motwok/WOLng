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

#include "modules/docker-common/http.hpp"
#include "modules/docker-portainer/docker_portainer.hpp"
#include "modules/docker-portainer/portainer_backend.hpp"
#include "unit/fakes.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <fstream>
#include <map>
#include <sstream>
#include <thread>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

using namespace wolng;

namespace {

PortainerResponse recorded(const std::string& name)
{
    std::ifstream in(std::string(WOLNG_SOURCE_DIR) + "/tests/data/portainer/" + name + ".http", std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    const auto r = **parse_http_response(s.str(), true);
    return PortainerResponse{r.status, r.body};
}

class FakePortainer : public PortainerTransport {
public:
    Expected<PortainerResponse> request(std::string_view method, const std::string& path,
                                        const std::string& body) override
    {
        const auto key = std::string(method) + " " + path;
        requests.push_back(key);
        bodies[key] = body;
        const auto it = answers.find(key);
        if (it == answers.end()) {
            return make_error("err_portainer_connect", {"fake", key});
        }
        return it->second;
    }
    std::map<std::string, PortainerResponse> answers;
    std::vector<std::string> requests;
    std::map<std::string, std::string> bodies;
};

std::shared_ptr<FakePortainer> recorded_portainer()
{
    auto t = std::make_shared<FakePortainer>();
    t->answers["GET /api/system/version"] = recorded("version");
    t->answers["GET /api/stacks"] = recorded("stacks");
    t->answers["GET /api/stacks/1/file"] = recorded("file");
    t->answers["GET /api/stacks/1"] = recorded("stack");
    t->answers["POST /api/stacks/1/stop?endpointId=1"] = recorded("stop");
    t->answers["POST /api/stacks/1/start?endpointId=1"] = recorded("start");
    t->answers["PUT /api/stacks/1?endpointId=1"] = recorded("update");
    return t;
}

const Machine demo{"1/demo", "demo", {}};

} // namespace

TEST(Portainer, Version)
{
    EXPECT_EQ(portainer_version_ok("2.19.0"), true);
    EXPECT_EQ(portainer_version_ok("2.45.4"), true);
    EXPECT_EQ(portainer_version_ok("3.0"), true);
    EXPECT_EQ(portainer_version_ok("2.18.4"), false);
    EXPECT_FALSE(portainer_version_ok("2"));
    EXPECT_FALSE(portainer_version_ok("x.19"));
    EXPECT_FALSE(portainer_version_ok("2.y"));
}

TEST(Portainer, ParseStacks)
{
    const auto stacks = parse_stacks(recorded("stacks").body);
    ASSERT_TRUE(stacks);
    ASSERT_EQ(stacks->size(), 1U);
    EXPECT_EQ((*stacks)[0].id, 1);
    EXPECT_EQ((*stacks)[0].endpoint, 1);
    EXPECT_EQ((*stacks)[0].name, "demo");
    EXPECT_EQ((*stacks)[0].status, 1);
    EXPECT_FALSE((*stacks)[0].git);
    EXPECT_EQ((*stacks)[0].env, R"([{"name":"A","value":"1"}])");
    const auto mixed = parse_stacks(R"([1, {"Type":1,"Id":2,"Name":"swarm"}, {"Type":2,"Id":"3","Name":"x"},
        {"Type":2,"Id":4,"Name":""}, {"Type":2,"Id":5,"Name":"git","EndpointId":3,"GitConfig":{"URL":"u"},"Env":null}])");
    ASSERT_EQ(mixed->size(), 1U);
    EXPECT_EQ((*mixed)[0].name, "git");
    EXPECT_TRUE((*mixed)[0].git);
    EXPECT_EQ((*mixed)[0].env, "[]");
    EXPECT_EQ(parse_stacks("{}").error().id, "err_portainer_response");
}

TEST(Portainer, StackFileMacs)
{
    const auto file = nlohmann::json::parse(recorded("file").body)["StackFileContent"].get<std::string>();
    const auto macs = stack_file_macs(file);
    ASSERT_TRUE(macs);
    ASSERT_EQ(macs->size(), 1U);
    EXPECT_EQ(format_mac((*macs)[0]), "02:00:00:00:B0:01");
    const auto list = stack_file_macs("services:\n  a:\n    labels:\n      - other\n      - [nested]\n"
                                      "      - de.mo2000.wolng.stack.mac=02:00:00:00:B0:02, 02:00:00:00:B0:02, bad\n"
                                      "  b:\n    labels:\n      de.mo2000.wolng.stack.mac: [x]\n"
                                      "  c:\n    image: x\n  d: plain\n  e:\n    labels:\n      other: 1\n");
    ASSERT_TRUE(list) << list.error().args[0];
    ASSERT_EQ(list->size(), 1U);
    EXPECT_EQ(format_mac((*list)[0]), "02:00:00:00:B0:02");
    EXPECT_TRUE(stack_file_macs("name: x\n")->empty());
    const auto broken = stack_file_macs("services:\n  a: [1, 2\n  b: }\n");
    ASSERT_FALSE(broken);
    EXPECT_EQ(broken.error().id, "err_portainer_yaml");
}

TEST(Portainer, Errors)
{
    EXPECT_EQ(portainer_error(recorded("unauthorized")).id, "err_portainer_auth");
    const auto e = portainer_error(recorded("stop_again"));
    EXPECT_EQ(e.id, "err_portainer");
    EXPECT_EQ(e.args, (std::vector<std::string>{"400", "Stack is already inactive"}));
    EXPECT_EQ(portainer_error(PortainerResponse{502, "Bad gateway\nmore"}).args[1], "Bad gateway");
}

TEST(Portainer, List)
{
    auto t = recorded_portainer();
    PortainerBackend b(t, "portainer");
    const auto machines = b.list();
    ASSERT_TRUE(machines) << machines.error().id;
    ASSERT_EQ(machines->size(), 1U);
    EXPECT_EQ((*machines)[0].id, "1/demo");
    EXPECT_EQ((*machines)[0].name, "demo");
    EXPECT_EQ(format_mac((*machines)[0].macs[0]), "02:00:00:00:B0:01");

    // A stack without MACs or with a broken file is no target.
    t->answers["GET /api/stacks/1/file"] = PortainerResponse{200, R"({"StackFileContent":"services: [\n"})"};
    EXPECT_TRUE(b.list()->empty());
    t->answers["GET /api/stacks/1/file"] = PortainerResponse{500, "{}"};
    EXPECT_EQ(b.list().error().id, "err_portainer");
    t->answers["GET /api/stacks"] = recorded("unauthorized");
    EXPECT_EQ(b.list().error().id, "err_portainer_auth");
    t->answers["GET /api/system/version"] = PortainerResponse{200, R"({"ServerVersion":"2.18.1"})"};
    const auto old = b.list();
    EXPECT_EQ(old.error().id, "err_portainer_version");
    EXPECT_EQ(old.error().args[0], "2.18.1");
    t->answers["GET /api/system/version"] = PortainerResponse{200, "[]"};
    EXPECT_EQ(b.list().error().id, "err_portainer_response");
    t->answers.erase("GET /api/system/version");
    EXPECT_EQ(b.list().error().id, "err_portainer_connect");

    PortainerBackend no_key(nullptr, "pk");
    const auto missing = no_key.list();
    EXPECT_EQ(missing.error().id, "err_portainer_key");
    EXPECT_EQ(missing.error().args[0], "pk");
}

TEST(Portainer, Perform)
{
    auto t = recorded_portainer();
    PortainerBackend b(t, "portainer");
    // Not listed yet: listed on demand.
    EXPECT_EQ(b.perform(demo, Action::start).state, "running");
    EXPECT_EQ(b.perform(demo, Action::shutdown).kind, Outcome::Kind::executed);
    EXPECT_EQ(t->requests.back(), "POST /api/stacks/1/stop?endpointId=1");
    EXPECT_EQ(b.perform(demo, Action::shutdown_now).kind, Outcome::Kind::executed);
    t->requests.clear();
    EXPECT_EQ(b.perform(demo, Action::restart).kind, Outcome::Kind::executed);
    EXPECT_EQ(t->requests, (std::vector<std::string>{"GET /api/stacks/1", "POST /api/stacks/1/stop?endpointId=1",
                                                     "POST /api/stacks/1/start?endpointId=1"}));
    EXPECT_EQ(b.state(demo).value(), "running");

    // Update of a stack from a file: the file and Env again, with pullImage.
    EXPECT_EQ(b.perform(demo, Action::update).kind, Outcome::Kind::executed);
    const auto body = nlohmann::json::parse(t->bodies["PUT /api/stacks/1?endpointId=1"]);
    EXPECT_EQ(body["pullImage"], true);
    EXPECT_EQ(body["prune"], false);
    EXPECT_EQ(body["env"][0]["name"], "A");
    EXPECT_NE(body["stackFileContent"].get<std::string>().find("de.mo2000.wolng.stack.mac"), std::string::npos);
    t->answers["GET /api/stacks/1/file"] = recorded("stack_missing");
    EXPECT_EQ(b.perform(demo, Action::update).error->id, "err_portainer");

    // Stopped.
    auto stopped = nlohmann::json::parse(recorded("stack").body);
    stopped["Status"] = 2;
    t->answers["GET /api/stacks/1"] = PortainerResponse{200, stopped.dump()};
    EXPECT_EQ(b.state(demo).value(), "stopped");
    for (const auto action : {Action::shutdown, Action::shutdown_now, Action::restart}) {
        EXPECT_EQ(b.perform(demo, action).state, "stopped");
    }
    EXPECT_EQ(b.perform(demo, Action::start).kind, Outcome::Kind::executed);
    t->answers["POST /api/stacks/1/start?endpointId=1"] = recorded("start_running");
    const auto conflict = b.perform(demo, Action::start);
    EXPECT_EQ(conflict.error->args, (std::vector<std::string>{"409", "Unable to start stack"}));

    // A stack from Git is redeployed from Git (UPD-4).
    stopped["GitConfig"] = nlohmann::json{{"URL", "https://example.invalid/repo.git"}};
    t->answers["GET /api/stacks/1"] = PortainerResponse{200, stopped.dump()};
    t->answers["PUT /api/stacks/1/git/redeploy?endpointId=1"] = PortainerResponse{200, "{}"};
    EXPECT_EQ(b.perform(demo, Action::update).kind, Outcome::Kind::executed);
    EXPECT_EQ(t->bodies["PUT /api/stacks/1/git/redeploy?endpointId=1"],
              R"({"pullImage":true,"prune":false,"env":[{"name":"A","value":"1"}]})");

    // Restart: stop fails, start is not tried.
    t->answers["GET /api/stacks/1"] = recorded("stack");
    t->answers["POST /api/stacks/1/stop?endpointId=1"] = recorded("stop_again");
    t->requests.clear();
    EXPECT_EQ(b.perform(demo, Action::restart).kind, Outcome::Kind::failed);
    EXPECT_EQ(t->requests.back(), "POST /api/stacks/1/stop?endpointId=1");

    t->answers["GET /api/stacks/1"] = recorded("stack_missing");
    EXPECT_EQ(b.perform(demo, Action::start).error->id, "err_portainer");
    EXPECT_EQ(b.state(demo).error().id, "err_portainer");

    // Unknown stacks: listed again, then missing; the list fails.
    t->answers["GET /api/stacks/1/file"] = recorded("file");
    const Machine other{"1/other", "other", {}};
    EXPECT_EQ(b.perform(other, Action::start).error->id, "err_portainer_missing");
    EXPECT_EQ(b.state(other).error().id, "err_portainer_missing");
    t->answers.erase("GET /api/stacks");
    EXPECT_EQ(b.perform(other, Action::start).error->id, "err_portainer_connect");

    EXPECT_TRUE(b.supports(demo, Action::update));
    EXPECT_FALSE(b.supports(demo, Action::stop));
    EXPECT_FALSE(b.supports(demo, Action::reset));
}

TEST(Portainer, Module)
{
    test::FakeModuleHost host;
    host.inline_worker.hold = true;
    auto module = make_docker_portainer_module(host);
    EXPECT_EQ(module->name(), "docker-portainer");
    ServiceConfig c = default_config();
    module->configure(c);
    EXPECT_FALSE(module->supports(Target{}, Action::start, true)); // no url
    c.portainer_url = "https://portainer.invalid:9443/";
    module->configure(c);
    EXPECT_TRUE(module->supports(Target{}, Action::start, true));
    EXPECT_FALSE(module->supports(Target{}, Action::stop, true));
    host.secrets["portainer"] = Secret(std::vector<std::uint8_t>{'k'});
    module->configure(c);
    EXPECT_TRUE(module->supports(Target{}, Action::update, true));
    c.portainer_enabled = false;
    module->configure(c);
    EXPECT_FALSE(module->supports(Target{}, Action::start, true));
    module->stop();
}

namespace {

#if defined(_WIN32)
using Socket = SOCKET;
void close_socket(Socket s)
{
    closesocket(s);
}
#else
using Socket = int;
void close_socket(Socket s)
{
    close(s);
}
#endif

// Plain HTTP on 127.0.0.1: answers each connection with the next reply and keeps the requests.
class HttpServer {
public:
    explicit HttpServer(std::vector<std::string> replies)
    {
#if defined(_WIN32)
        WSADATA data;
        WSAStartup(MAKEWORD(2, 2), &data);
#endif
        fd_ = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
        listen(fd_, 4);
        socklen_t len = sizeof(addr);
        getsockname(fd_, reinterpret_cast<sockaddr*>(&addr), &len);
        port_ = ntohs(addr.sin_port);
        thread_ = std::thread([this, replies = std::move(replies)] {
            for (const auto& reply : replies) {
                const auto c = accept(fd_, nullptr, nullptr);
#if defined(__APPLE__)
                int one = 1;
                setsockopt(c, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
                std::string request;
                char buffer[4096];
                for (;;) {
                    const auto n = recv(c, buffer, sizeof(buffer), 0);
                    if (n <= 0) {
                        break;
                    }
                    request.append(buffer, static_cast<std::size_t>(n));
                    const auto end = request.find("\r\n\r\n");
                    const auto length = request.find("Content-Length: ");
                    const auto body = length == std::string::npos ? 0 : std::stoul(request.substr(length + 16));
                    if (end != std::string::npos && request.size() >= end + 4 + body) {
                        break;
                    }
                }
                requests.push_back(request);
#if defined(MSG_NOSIGNAL)
                const int flags = MSG_NOSIGNAL;
#else
                const int flags = 0;
#endif
                for (std::size_t sent = 0; sent < reply.size();) {
                    const auto n = send(c, reply.data() + sent, static_cast<int>(reply.size() - sent), flags);
                    if (n <= 0) {
                        break;
                    }
                    sent += static_cast<std::size_t>(n);
                }
                close_socket(c);
            }
        });
    }
    ~HttpServer()
    {
        if (thread_.joinable()) {
            thread_.join();
        }
    }

    std::string url() const { return "http://127.0.0.1:" + std::to_string(port_) + "/"; }
    // Waits for the last reply and closes the port.
    std::vector<std::string> finish()
    {
        thread_.join();
        close_socket(fd_);
        return requests;
    }

private:
    Socket fd_;
    std::uint16_t port_ = 0;
    std::thread thread_;
    std::vector<std::string> requests;
};

std::string reply(int status, const std::string& body)
{
    return "HTTP/1.1 " + std::to_string(status) + " X\r\nContent-Length: " + std::to_string(body.size()) +
           "\r\nConnection: close\r\n\r\n" + body;
}

} // namespace

TEST(Portainer, CurlTransport)
{
    const std::string big(16 * 1024 * 1024 + 1, 'x');
    HttpServer server({reply(200, R"({"a":1})"), reply(204, ""), reply(201, "{}"), reply(200, big)});
    auto keyed =
        make_curl_transport(server.url(), Secret(std::vector<std::uint8_t>{'k', '1'}), true, std::chrono::seconds(20));
    auto plain = make_curl_transport(server.url(), Secret(), false, std::chrono::seconds(20));
    const auto got = keyed->request("GET", "/api/x");
    ASSERT_TRUE(got) << got.error().args[1];
    EXPECT_EQ(got->status, 200);
    EXPECT_EQ(got->body, R"({"a":1})");
    EXPECT_EQ(plain->request("POST", "/api/y")->status, 204);
    EXPECT_EQ(plain->request("PUT", "/api/z", R"({"b":2})")->status, 201);
    EXPECT_EQ(plain->request("GET", "/api/big").error().id, "err_portainer_connect");
    const auto requests = server.finish();
    ASSERT_EQ(requests.size(), 4U);
    EXPECT_EQ(requests[0].rfind("GET /api/x HTTP/1.1\r\n", 0), 0U) << requests[0];
    EXPECT_NE(requests[0].find("X-API-Key: k1\r\n"), std::string::npos);
    EXPECT_EQ(requests[1].rfind("POST /api/y HTTP/1.1\r\n", 0), 0U) << requests[1];
    EXPECT_EQ(requests[1].find("X-API-Key"), std::string::npos);
    EXPECT_NE(requests[1].find("Content-Length: 0\r\n"), std::string::npos);
    EXPECT_NE(requests[2].find("Content-Type: application/json\r\n"), std::string::npos);
    EXPECT_EQ(requests[2].substr(requests[2].size() - 7), R"({"b":2})");

    // Nothing listens on the port any more.
    const auto refused = plain->request("GET", "/api/x");
    EXPECT_EQ(refused.error().id, "err_portainer_connect");
}
