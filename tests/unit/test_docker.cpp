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
#include "modules/docker-common/http.hpp"
#include "modules/docker-compose/docker_compose.hpp"
#include "modules/docker-container/docker_container.hpp"
#include "unit/fakes.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <fstream>
#include <map>
#include <sstream>
#include <thread>

using namespace wolng;

namespace {

std::string recorded(const std::string& name)
{
    std::ifstream in(std::string(WOLNG_SOURCE_DIR) + "/tests/data/docker/" + name + ".http", std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

HttpResponse response(const std::string& name)
{
    return **parse_http_response(recorded(name), true);
}

HttpResponse make_response(int status, std::string body = {})
{
    return HttpResponse{status, std::move(body)};
}

// Answers requests from a table; records them (TST-1: recorded real answers).
class FakeTransport : public DockerTransport {
public:
    Expected<HttpResponse> request(std::string_view method, const std::string& target, const std::string& body) override
    {
        const auto key = std::string(method) + " " + target;
        requests.push_back(key);
        bodies[key] = body;
        const auto it = answers.find(key);
        if (it == answers.end()) {
            return make_error("err_docker_connect", {"fake", key});
        }
        return it->second;
    }
    std::map<std::string, HttpResponse> answers;
    std::vector<std::string> requests;
    std::map<std::string, std::string> bodies;
};

const std::string list_path = "GET /v1.43/containers/json?all=1";

std::shared_ptr<FakeTransport> recorded_daemon()
{
    auto t = std::make_shared<FakeTransport>();
    t->answers["GET /version"] = response("version");
    t->answers[list_path] = response("containers");
    return t;
}

Mac m(const char* text)
{
    return *parse_mac(text);
}

} // namespace

TEST(Http, Request)
{
    EXPECT_EQ(http_request("GET", "/version"), "GET /version HTTP/1.1\r\nHost: docker\r\nConnection: close\r\n\r\n");
    EXPECT_EQ(http_request("POST", "/c", "{}"), "POST /c HTTP/1.1\r\nHost: docker\r\nContent-Type: application/json\r\n"
                                                "Content-Length: 2\r\nConnection: close\r\n\r\n{}");
    EXPECT_EQ(http_request("DELETE", "/d"), "DELETE /d HTTP/1.1\r\nHost: docker\r\nConnection: close\r\n\r\n");
    EXPECT_EQ(http_request("POST", "/x"),
              "POST /x HTTP/1.1\r\nHost: docker\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
}

TEST(Http, Parse)
{
    const auto version = response("version");
    EXPECT_EQ(version.status, 200);
    EXPECT_EQ(version.body.front(), '{');
    EXPECT_NE(response("containers").body.find("demo-db-1"), std::string::npos);
    EXPECT_EQ(response("start_running").status, 304);
    EXPECT_EQ(response("restart").status, 204);
    EXPECT_EQ(response("kill_stopped").status, 409);

    const auto parse = [](const std::string& text, bool eof) { return parse_http_response(text, eof); };
    EXPECT_FALSE(parse("HTTP/1.1 200 OK\r\n", false));
    EXPECT_EQ(parse("HTTP/1.1 200 OK\r\n", true)->error().id, "err_http");
    EXPECT_FALSE(*parse("HTTP/2 200\r\n\r\n", false));
    EXPECT_FALSE(*parse("HTTP/1.1 099 x\r\n\r\n", false));
    EXPECT_FALSE(*parse("HTTP/1.1 200 OK\r\nbroken\r\n\r\n", false));
    EXPECT_FALSE(*parse("HTTP/1.1 200 OK\r\nContent-Length: x\r\n\r\n", false));
    EXPECT_FALSE(parse("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nab", false));
    EXPECT_FALSE(*parse("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nab", true));
    EXPECT_EQ((*parse("HTTP/1.1 200 OK\r\ncontent-length: 2\r\n\r\nabcd", false))->body, "ab");
    EXPECT_FALSE(parse("HTTP/1.1 200 OK\r\n\r\nab", false));
    EXPECT_EQ((*parse("HTTP/1.1 200 OK\r\n\r\nab", true))->body, "ab");
    const std::string chunked = "HTTP/1.1 200 OK\r\nTransfer-Encoding: Chunked\r\n\r\n";
    EXPECT_EQ((*parse(chunked + "2;x=1\r\nab\r\n1\r\nc\r\n0\r\n\r\n", false))->body, "abc");
    EXPECT_FALSE(parse(chunked + "2\r\na", false));
    EXPECT_FALSE(parse(chunked + "2", false));
    EXPECT_FALSE(*parse(chunked + "2\r\na", true));
    EXPECT_FALSE(*parse(chunked + "zz\r\n", false));
    EXPECT_FALSE(*parse(chunked + "\r\n", false));
    EXPECT_FALSE(*parse(chunked + "2zz\r\n", false));
    EXPECT_FALSE(*parse(chunked + "FFFFFFFF\r\n", false));

    std::vector<std::string> pieces{"HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\na", "bc"};
    std::size_t i = 0;
    const auto r = read_http_response([&](char* buffer, std::size_t) -> Expected<std::size_t> {
        const auto& p = pieces[i++];
        std::copy(p.begin(), p.end(), buffer);
        return p.size();
    });
    EXPECT_EQ(r->body, "abc");
    const auto failed =
        read_http_response([](char*, std::size_t) -> Expected<std::size_t> { return make_error("err_x"); });
    EXPECT_EQ(failed.error().id, "err_x");
    const auto huge = read_http_response([](char* buffer, std::size_t size) -> Expected<std::size_t> {
        std::fill(buffer, buffer + size, 'x');
        return size;
    });
    EXPECT_EQ(huge.error().args.front(), "response too large");
}

TEST(Docker, ApiVersion)
{
    EXPECT_EQ(*docker_api_prefix(response("version").body), "/v1.43");
    EXPECT_EQ(*docker_api_prefix(R"({"ApiVersion":"1.50","MinAPIVersion":"1.44"})"), "/v1.44");
    EXPECT_EQ(docker_api_prefix(R"({"ApiVersion":"1.41","MinAPIVersion":"1.12"})").error().id, "err_docker_api_old");
    EXPECT_EQ(docker_api_prefix("[]").error().id, "err_docker_response");
    EXPECT_FALSE(docker_api_prefix(R"({"ApiVersion":"1","MinAPIVersion":"1.12"})"));
    EXPECT_FALSE(docker_api_prefix(R"({"ApiVersion":"x.1","MinAPIVersion":"1.12"})"));
    EXPECT_FALSE(docker_api_prefix(R"({"ApiVersion":"1.y","MinAPIVersion":"1.12"})"));
    EXPECT_FALSE(docker_api_prefix(R"({"ApiVersion":1.47})"));
}

TEST(Docker, Containers)
{
    const auto list = parse_containers(response("containers").body);
    ASSERT_TRUE(list);
    ASSERT_EQ(list->size(), 4U);
    const auto& idle = (*list)[0];
    EXPECT_EQ(idle.name, "idle");
    EXPECT_EQ(idle.state, "created");
    EXPECT_FALSE(idle.running());
    const auto& web = (*list)[1];
    EXPECT_EQ(web.label_macs, std::vector<Mac>{m("02:00:00:00:00:21")});
    EXPECT_EQ(web.network_macs, std::vector<Mac>{m("02:42:ac:12:00:02")});
    EXPECT_TRUE(web.running());
    const auto& app = (*list)[2];
    EXPECT_EQ(app.project, "demo");
    EXPECT_EQ(app.service, "app");
    EXPECT_EQ(app.working_dir, "/demo");

    const auto machines = docker_machines(*list);
    ASSERT_EQ(machines.size(), 4U);
    EXPECT_EQ(machines[1], (Machine{"web", "web", {m("02:00:00:00:00:21"), m("02:42:ac:12:00:02")}}));

    // Odd but valid input.
    const auto odd = parse_containers(
        R"([{"Id":"1","Names":["x"],"Labels":null,"NetworkSettings":{"Networks":{"n":null,"o":{"MacAddress":"02:00:00:00:00:01"}}}},
            {"Id":"2","Names":["/y"],"Labels":{"de.mo2000.wolng.mac":"02:00:00:00:00:01, bad,02:00:00:00:00:01",
             "de.mo2000.wolng.stack.mac":"02:00:00:00:00:05","com.docker.compose.project":"p",
             "com.docker.compose.depends_on":"a,,b:x"},"NetworkSettings":{"Networks":{"o":{"MacAddress":"02:00:00:00:00:01"}}}},
            {"Id":"3","Names":["/z"],"NetworkSettings":null,
             "Labels":{"de.mo2000.wolng.stack.mac":"02:00:00:00:00:05,02:00:00:00:00:06","com.docker.compose.project":"p"}}])");
    ASSERT_TRUE(odd);
    EXPECT_EQ((*odd)[0].name, "x");
    EXPECT_EQ(docker_machines(*odd)[1].macs.size(), 1U);
    for (const auto* bad : {"{}", "[1]", R"([{"Id":"1"}])", R"([{"Names":["/a"]}])", R"([{"Id":"1","Names":[]}])",
                            R"([{"Id":"1","Names":[1]}])", R"([{"Id":"1","Names":["/"]}])"}) {
        EXPECT_EQ(parse_containers(bad).error().id, "err_docker_response") << bad;
    }
}

TEST(Docker, BackendContainers)
{
    auto t = recorded_daemon();
    t->answers["POST /v1.43/containers/f7ca42df0ea02e6a71457df2de1ce43cf823e4d16d76a5519dc8d1111e249816/restart?t=0"] =
        response("restart");
    t->answers["POST /v1.43/containers/f7ca42df0ea02e6a71457df2de1ce43cf823e4d16d76a5519dc8d1111e249816/stop"] =
        response("start_running");
    t->answers["POST /v1.43/containers/f7ca42df0ea02e6a71457df2de1ce43cf823e4d16d76a5519dc8d1111e249816/kill"] =
        response("kill_stopped");
    DockerBackend b(t);
    const auto list = b.list();
    ASSERT_TRUE(list);
    EXPECT_EQ(list->size(), 4U);
    EXPECT_EQ(t->requests, (std::vector<std::string>{"GET /version", list_path}));

    const Machine web{"web", "web", {}};
    EXPECT_EQ(b.perform(web, Action::reset).kind, Outcome::Kind::executed);
    EXPECT_EQ(t->requests.size(), 4U); // the API version is kept
    const auto unchanged = b.perform(web, Action::shutdown);
    EXPECT_EQ(unchanged.kind, Outcome::Kind::unchanged);
    EXPECT_EQ(unchanged.state, "running");
    const auto failed = b.perform(web, Action::stop);
    EXPECT_EQ(failed.error->id, "err_docker");
    EXPECT_EQ(failed.error->args[0], "409");
    EXPECT_NE(failed.error->args[1].find("is not running"), std::string::npos);
    EXPECT_EQ(b.perform(web, Action::start).state, "running"); // DK-5
    EXPECT_EQ(b.perform(Machine{"idle", "idle", {}}, Action::stop).state, "created");
    t->answers["POST /v1.43/containers/" + parse_containers(response("containers").body)->at(0).id + "/start"] =
        make_response(204);
    EXPECT_EQ(b.perform(Machine{"idle", "idle", {}}, Action::start).kind, Outcome::Kind::executed);
    EXPECT_EQ(b.perform(Machine{"gone", "gone", {}}, Action::start).error->id, "err_docker_missing");
    EXPECT_EQ(b.perform(web, Action::restart).error->id, "err_docker_connect");
    EXPECT_EQ(*b.state(web), "running");
    EXPECT_EQ(b.state(Machine{"gone", "", {}}).error().id, "err_docker_missing");
}

TEST(Docker, BackendErrors)
{
    auto t = std::make_shared<FakeTransport>();
    DockerBackend b(t);
    EXPECT_EQ(b.list().error().id, "err_docker_connect");
    EXPECT_EQ(b.perform(Machine{"x", "", {}}, Action::start).error->id, "err_docker_connect");
    EXPECT_EQ(b.state(Machine{"x", "", {}}).error().id, "err_docker_connect");
    t->answers["GET /version"] = make_response(500, "plain text\n");
    EXPECT_EQ(b.list().error().args, (std::vector<std::string>{"500", "plain text"}));
    t->answers["GET /version"] = make_response(200, R"({"ApiVersion":"1.40","MinAPIVersion":"1.12"})");
    EXPECT_EQ(b.list().error().id, "err_docker_api_old");
    t->answers["GET /version"] = response("version");
    EXPECT_EQ(b.list().error().id, "err_docker_connect");
    EXPECT_EQ(b.state(Machine{"x", "", {}}).error().id, "err_docker_connect");
    EXPECT_EQ(b.perform(Machine{"x", "", {}}, Action::start).error->id, "err_docker_connect");
    t->answers[list_path] = make_response(404, R"({"message":""})");
    EXPECT_EQ(b.list().error().args, (std::vector<std::string>{"404", R"({"message":""})"}));
}

#if !defined(_WIN32)

#include "platform/posix/api.hpp"

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <cstdio>

namespace {

// One-shot HTTP server on a Unix socket.
class UnixServer {
public:
    explicit UnixServer(std::string reply) : path_("/tmp/wolng-docker-" + std::to_string(getpid()) + ".sock")
    {
        ::signal(SIGPIPE, SIG_IGN);
        ::unlink(path_.c_str());
        fd_ = ::socket(AF_UNIX, SOCK_STREAM, 0);
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        std::snprintf(addr.sun_path, sizeof addr.sun_path, "%s", path_.c_str());
        ::bind(fd_, reinterpret_cast<sockaddr*>(&addr), sizeof addr);
        ::listen(fd_, 1);
        thread_ = std::thread([this, reply = std::move(reply)] {
            const int c = ::accept(fd_, nullptr, nullptr);
            char buffer[4096];
            while (request.find("\r\n\r\n") == std::string::npos) {
                const auto n = ::read(c, buffer, sizeof buffer);
                if (n <= 0) {
                    break;
                }
                request.append(buffer, static_cast<std::size_t>(n));
            }
            (void)!::write(c, reply.data(), reply.size());
            ::close(c);
        });
    }
    ~UnixServer()
    {
        ::shutdown(fd_, SHUT_RDWR);
        thread_.join();
        ::close(fd_);
        ::unlink(path_.c_str());
    }
    const std::string& path() const { return path_; }
    std::string request;

private:
    std::string path_;
    int fd_ = -1;
    std::thread thread_;
};

struct PosixTransport : ::testing::Test {
    PosixApi saved = posix_api();
    void TearDown() override { posix_api() = saved; }
};

} // namespace

TEST_F(PosixTransport, Exchange)
{
    std::optional<std::string> request;
    {
        UnixServer server("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
        const auto r = make_docker_transport(server.path())->request("GET", "/version");
        ASSERT_TRUE(r) << r.error().args.back();
        EXPECT_EQ(r->body, "ok");
        request = server.request;
    }
    EXPECT_EQ(*request, http_request("GET", "/version"));

    EXPECT_EQ(make_docker_transport("/nonexistent/docker.sock")->request("GET", "/").error().id, "err_docker_connect");
    EXPECT_FALSE(make_docker_transport(std::string(200, 'x'))->request("GET", "/"));
    posix_api().socket = [](int, int, int) {
        errno = EMFILE;
        return -1;
    };
    EXPECT_FALSE(make_docker_transport("/x")->request("GET", "/"));
}

TEST_F(PosixTransport, SendAndReadErrors)
{
    static int calls = 0;
    {
        UnixServer server("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
        calls = 0;
        posix_api().sendto = [](int fd, const void* b, std::size_t n, int f, const sockaddr* a, socklen_t l) {
            if (calls++ == 0) {
                errno = EINTR;
                return ssize_t{-1};
            }
            return ::sendto(fd, b, n, f, a, l);
        };
        posix_api().read = [](int fd, void* b, std::size_t n) {
            if (calls++ == 2) {
                errno = EINTR;
                return ssize_t{-1};
            }
            return ::read(fd, b, n);
        };
        EXPECT_TRUE(make_docker_transport(server.path())->request("POST", "/x"));
    }
    {
        UnixServer server("");
        posix_api().sendto = [](int, const void*, std::size_t, int, const sockaddr*, socklen_t) {
            errno = EPIPE;
            return ssize_t{-1};
        };
        EXPECT_FALSE(make_docker_transport(server.path())->request("GET", "/"));
    }
    posix_api() = saved;
    {
        UnixServer server("HTTP/1.1 200 OK\r\n\r\n");
        posix_api().read = [](int, void*, std::size_t) {
            errno = EIO;
            return ssize_t{-1};
        };
        EXPECT_EQ(make_docker_transport(server.path())->request("GET", "/").error().id, "err_docker_connect");
    }
}

#else

#include "platform/windows/api.hpp"

namespace {

// One-shot HTTP server on a named pipe.
class PipeServer {
public:
    explicit PipeServer(std::string reply) : path_(R"(\\.\pipe\wolng-docker-)" + std::to_string(GetCurrentProcessId()))
    {
        pipe_ = CreateNamedPipeA(path_.c_str(), PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_WAIT, 1, 65536, 65536, 0,
                                 nullptr);
        thread_ = std::thread([this, reply = std::move(reply)] {
            ConnectNamedPipe(pipe_, nullptr);
            char buffer[4096];
            while (request.find("\r\n\r\n") == std::string::npos) {
                DWORD n = 0;
                if (!ReadFile(pipe_, buffer, sizeof buffer, &n, nullptr) || n == 0) {
                    break;
                }
                request.append(buffer, n);
            }
            DWORD written = 0;
            WriteFile(pipe_, reply.data(), static_cast<DWORD>(reply.size()), &written, nullptr);
            FlushFileBuffers(pipe_);
            DisconnectNamedPipe(pipe_);
        });
    }
    ~PipeServer()
    {
        thread_.join();
        CloseHandle(pipe_);
    }
    const std::string& path() const { return path_; }
    std::string request;

private:
    std::string path_;
    HANDLE pipe_ = INVALID_HANDLE_VALUE;
    std::thread thread_;
};

struct WinTransport : ::testing::Test {
    WinApi saved = win_api();
    void TearDown() override { win_api() = saved; }
};

} // namespace

TEST_F(WinTransport, Exchange)
{
    {
        PipeServer server("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
        const auto r = make_docker_transport(server.path())->request("GET", "/version");
        ASSERT_TRUE(r) << r.error().args.back();
        EXPECT_EQ(r->body, "ok");
    }
    EXPECT_EQ(make_docker_transport(R"(\\.\pipe\wolng-none)")->request("GET", "/").error().id, "err_docker_connect");
}

TEST_F(WinTransport, BusyAndErrors)
{
    static int calls = 0;
    {
        PipeServer server("HTTP/1.1 200 OK\r\n\r\nabc");
        calls = 0;
        win_api().CreateFileW = [](LPCWSTR a, DWORD b, DWORD c, LPSECURITY_ATTRIBUTES d, DWORD e, DWORD f, HANDLE g) {
            if (calls++ == 0) {
                SetLastError(ERROR_PIPE_BUSY);
                return INVALID_HANDLE_VALUE;
            }
            return ::CreateFileW(a, b, c, d, e, f, g);
        };
        win_api().ReadFile = [](HANDLE h, LPVOID b, DWORD n, LPDWORD read, LPOVERLAPPED o) {
            const BOOL ok = ::ReadFile(h, b, n, read, o);
            if (ok && calls++ == 2) {
                SetLastError(ERROR_MORE_DATA);
                return FALSE;
            }
            return ok;
        };
        const auto r = make_docker_transport(server.path())->request("GET", "/");
        ASSERT_TRUE(r);
        EXPECT_EQ(r->body, "abc");
    }
    win_api() = saved;
    {
        PipeServer server("");
        win_api().WriteFile = [](HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED) {
            SetLastError(ERROR_NO_DATA);
            return FALSE;
        };
        EXPECT_FALSE(make_docker_transport(server.path())->request("GET", "/"));
    }
    win_api() = saved;
    {
        PipeServer server("x");
        win_api().ReadFile = [](HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED) {
            SetLastError(ERROR_ACCESS_DENIED);
            return FALSE;
        };
        EXPECT_FALSE(make_docker_transport(server.path())->request("GET", "/"));
    }
}

#endif

TEST(Docker, ModuleFactories)
{
    wolng::test::FakeModuleHost host;
    host.inline_worker.hold = true;
    auto container = make_docker_container_module(host);
    auto compose = make_docker_compose_module(host);
    EXPECT_EQ(container->name(), "docker-container");
    EXPECT_EQ(compose->name(), "docker-compose");
    ServiceConfig c = default_config();
    container->configure(c);
    compose->configure(c);
    EXPECT_TRUE(container->supports(Target{}, Action::start, true));
    EXPECT_TRUE(compose->supports(Target{}, Action::start, true));
    c.docker_enabled = false;
    c.compose_enabled = false;
    container->configure(c);
    compose->configure(c);
    EXPECT_FALSE(container->supports(Target{}, Action::start, true));
    EXPECT_FALSE(compose->supports(Target{}, Action::start, true));
}

TEST(DockerUpdate, Helpers)
{
    EXPECT_EQ(pull_reference("busybox"), "busybox:latest");
    EXPECT_EQ(pull_reference("localhost:5000/app"), "localhost:5000/app:latest");
    EXPECT_EQ(pull_reference("localhost:5000/app:2"), "localhost:5000/app:2");
    EXPECT_EQ(url_component("a/b:c~d_e.f-g h"), "a%2Fb%3Ac~d_e.f-g%20h");
    EXPECT_FALSE(pull_error(response("update/pull").body));
    EXPECT_EQ(pull_error("{\"status\":\"x\"}\nnot json\n{\"error\":\"denied\"}\n"),
              std::optional<std::string>("denied"));

    const auto info = parse_inspect(response("update/inspect").body);
    ASSERT_TRUE(info);
    EXPECT_EQ(info->name, "web");
    EXPECT_EQ(info->reference, "mirror.gcr.io/library/busybox");
    EXPECT_TRUE(info->running);
    EXPECT_FALSE(info->compose);
    EXPECT_EQ(parse_inspect("{}").error().id, "err_docker_response");
    EXPECT_EQ(
        parse_inspect(
            R"({"Id":"1","Name":"x","Image":"i","Config":{"Image":"r","Labels":{"com.docker.compose.project":"p"}}})")
            ->compose,
        true);
}

TEST(DockerUpdate, RecreatePlan)
{
    const auto plan = recreate_plan(response("update/inspect").body, response("update/image").body, "busybox");
    ASSERT_TRUE(plan);
    const auto body = nlohmann::json::parse(plan->create_body);
    EXPECT_EQ(body["Image"], "busybox");
    EXPECT_EQ(body["Env"], nlohmann::json::array({"EXTRA=1"})); // PATH is the default of the image
    EXPECT_EQ(body["Cmd"], nlohmann::json::array({"sleep", "100000"}));
    EXPECT_EQ(body["Labels"]["de.mo2000.wolng.mac"], "02:00:00:00:00:21");
    EXPECT_FALSE(body.contains("Hostname"));
    EXPECT_EQ(body["MacAddress"], "0a:28:f4:6c:f9:46");
    EXPECT_EQ(body["NetworkingConfig"]["EndpointsConfig"]["bridge"]["MacAddress"], "0a:28:f4:6c:f9:46");
    EXPECT_TRUE(body["HostConfig"].is_object());
    ASSERT_EQ(plan->connect.size(), 1U);
    EXPECT_EQ(plan->connect[0].first, "second");
    EXPECT_EQ(plan->connect[0].second, R"({"MacAddress":"02:73:ef:4c:65:23"})");

    const auto make = [](const std::string& mode, const std::string& networks, const std::string& extra = {}) {
        return R"({"Id":"0123456789abcdef","Config":{"Hostname":"other","Cmd":["a"],"Labels":{"k":"v","x":"y"},
                   "Env":["A=1"]},"HostConfig":{"NetworkMode":")" +
               mode + R"("},"NetworkSettings":{"Networks":)" + networks + "}" + extra + "}";
    };
    const std::string image = R"({"Config":{"Cmd":["b"],"Labels":{"k":"v"},"Env":null}})";
    const auto host = nlohmann::json::parse(recreate_plan(make("host", R"({"host":{}})"), image, "r")->create_body);
    EXPECT_FALSE(host.contains("NetworkingConfig"));
    EXPECT_EQ(host["Hostname"], "other");
    EXPECT_EQ(host["Cmd"], nlohmann::json::array({"a"}));
    EXPECT_EQ(host["Labels"], (nlohmann::json{{"x", "y"}}));
    EXPECT_EQ(host["Env"], nlohmann::json::array({"A=1"}));
    EXPECT_FALSE(
        nlohmann::json::parse(recreate_plan(make("none", "{}"), image, "r")->create_body).contains("NetworkingConfig"));
    EXPECT_FALSE(nlohmann::json::parse(recreate_plan(make("container:x", R"({"a":{}})"), image, "r")->create_body)
                     .contains("NetworkingConfig"));
    EXPECT_FALSE(nlohmann::json::parse(recreate_plan(make("default", "null"), image, "r")->create_body)
                     .contains("NetworkingConfig"));
    const auto custom = recreate_plan(
        make("mynet", R"({"other":{"Aliases":["0123456789ab","app"],"IPAMConfig":{"IPv4Address":"10.0.0.5"},
                          "Links":null,"DriverOpts":{},"MacAddress":""},
                          "mynet":{"Aliases":null}})"),
        image, "r");
    const auto cj = nlohmann::json::parse(custom->create_body);
    EXPECT_EQ(cj["NetworkingConfig"]["EndpointsConfig"]["mynet"], nlohmann::json::object());
    EXPECT_FALSE(cj.contains("MacAddress"));
    EXPECT_EQ(custom->connect[0].second, R"({"Aliases":["app"],"IPAMConfig":{"IPv4Address":"10.0.0.5"}})");
    const auto missing = recreate_plan(make("gone", R"({"only":{"Aliases":["0123456789ab"]}})"), image, "r");
    EXPECT_TRUE(nlohmann::json::parse(missing->create_body)["NetworkingConfig"]["EndpointsConfig"].contains("only"));
    EXPECT_TRUE(missing->connect.empty());
    EXPECT_EQ(recreate_plan("{}", image, "r").error().id, "err_docker_response");
    EXPECT_EQ(recreate_plan(make("host", "{}"), "[]", "r").error().id, "err_docker_response");
}

namespace {

struct UpdateFixture {
    std::shared_ptr<FakeTransport> t = recorded_daemon();
    std::string id = parse_inspect(response("update/inspect").body)->id;
    std::string c = "/v1.43/containers/" + id;
    std::string pull = "POST /v1.43/images/create?fromImage=mirror.gcr.io%2Flibrary%2Fbusybox%3Alatest";
    std::string fresh = "GET /v1.43/images/mirror.gcr.io/library/busybox:latest/json";
    std::string old = "GET /v1.43/images/sha256:a46257e06c82ad85242d0d38077d0a52d9896389ca60a1a59d3463db586e5fa4/json";

    UpdateFixture()
    {
        // The recorded list knows web under another id; the update inspects the recorded container.
        const auto listed = parse_containers(response("containers").body)->at(1).id;
        c = "/v1.43/containers/" + listed;
        t->answers["GET " + c + "/json"] = response("update/inspect");
        t->answers[pull] = response("update/pull");
        t->answers[fresh] = make_response(200, R"({"Id":"sha256:new"})");
        t->answers[old] = response("update/image");
        t->answers["POST /v1.43/containers/" + id + "/stop"] = make_response(204);
        t->answers["POST /v1.43/containers/" + id + "/rename?name=web-wolng-old"] = make_response(204);
        t->answers["POST /v1.43/containers/" + id + "/rename?name=web"] = make_response(204);
        t->answers["POST /v1.43/containers/" + id + "/start"] = make_response(204);
        t->answers["POST /v1.43/containers/create?name=web"] = make_response(201, R"({"Id":"new1","Warnings":[]})");
        t->answers["POST /v1.43/networks/second/connect"] = make_response(200);
        t->answers["POST /v1.43/containers/new1/start"] = make_response(204);
        t->answers["DELETE /v1.43/containers/" + id] = make_response(204);
        t->answers["DELETE /v1.43/containers/new1?force=1"] = make_response(204);
    }
    Outcome run()
    {
        DockerBackend b(t);
        t->requests.clear();
        return b.perform(Machine{"web", "web", {}}, Action::update);
    }
    bool asked(const std::string& request) const
    {
        return std::find(t->requests.begin(), t->requests.end(), request) != t->requests.end();
    }
};

} // namespace

TEST(DockerUpdate, Recreate)
{
    UpdateFixture f;
    const auto o = f.run();
    EXPECT_EQ(o.kind, Outcome::Kind::executed);
    EXPECT_TRUE(f.asked("POST /v1.43/containers/" + f.id + "/stop"));
    EXPECT_TRUE(f.asked("POST /v1.43/containers/new1/start"));
    EXPECT_TRUE(f.asked("DELETE /v1.43/containers/" + f.id));
    EXPECT_EQ(f.t->bodies["POST /v1.43/networks/second/connect"],
              R"({"Container":"new1","EndpointConfig":{"MacAddress":"02:73:ef:4c:65:23"}})");
    EXPECT_NE(f.t->bodies["POST /v1.43/containers/create?name=web"].find("\"EXTRA=1\""), std::string::npos);

    // Up to date, pinned, managed by Compose.
    f.t->answers[f.fresh] = response("update/image_new");
    EXPECT_EQ(f.run().state, "up_to_date");
    auto pinned = response("update/inspect");
    const std::string image_ref = "\"Image\":\"mirror.gcr.io/library/busybox\"";
    pinned.body.replace(pinned.body.find(image_ref), image_ref.size(), "\"Image\":\"busybox@sha256:a46257e06c\"");
    f.t->answers["GET " + f.c + "/json"] = pinned;
    EXPECT_EQ(f.run().state, "pinned");
    f.t->answers["GET " + f.c + "/json"] = make_response(200, R"({"Id":"1","Name":"/web","Image":"sha256:1",
        "Config":{"Image":"sha256:1"}})");
    EXPECT_EQ(f.run().state, "pinned");
    f.t->answers["GET " + f.c + "/json"] = make_response(
        200,
        R"({"Id":"1","Name":"/web","Image":"i","Config":{"Image":"r","Labels":{"com.docker.compose.project":"p"}}})");
    const auto managed = f.run();
    EXPECT_EQ(managed.error->id, "err_docker_compose_managed");
    EXPECT_EQ(managed.reason, "compose_managed");
}

TEST(DockerUpdate, Failures)
{
    const auto fails = [](const std::function<void(UpdateFixture&)>& change) {
        UpdateFixture f;
        change(f);
        auto o = f.run();
        EXPECT_EQ(o.kind, Outcome::Kind::failed);
        return std::make_pair(o, f);
    };
    EXPECT_EQ(fails([](UpdateFixture& f) { f.t->answers.erase("GET " + f.c + "/json"); }).first.error->id,
              "err_docker_connect");
    EXPECT_EQ(fails([](UpdateFixture& f) {
                  f.t->answers["GET " + f.c + "/json"] = make_response(404, "{}");
              }).first.error->id,
              "err_docker");
    EXPECT_EQ(fails([](UpdateFixture& f) {
                  f.t->answers["GET " + f.c + "/json"] = make_response(200, "{}");
              }).first.error->id,
              "err_docker_response");
    EXPECT_EQ(
        fails([](UpdateFixture& f) { f.t->answers[f.pull] = response("update/pull_error"); }).first.error->args[0],
        "500");
    EXPECT_EQ(fails([](UpdateFixture& f) {
                  f.t->answers[f.pull] = make_response(200, "{\"error\":\"denied\"}\n");
              }).first.error->id,
              "err_docker_pull");
    EXPECT_EQ(fails([](UpdateFixture& f) { f.t->answers.erase(f.fresh); }).first.error->id, "err_docker_connect");
    EXPECT_EQ(fails([](UpdateFixture& f) { f.t->answers.erase(f.old); }).first.error->id, "err_docker_connect");
    EXPECT_EQ(fails([](UpdateFixture& f) { f.t->answers[f.old] = make_response(200, "[]"); }).first.error->id,
              "err_docker_response");
    EXPECT_EQ(fails([](UpdateFixture& f) {
                  f.t->answers["POST /v1.43/containers/" + f.id + "/stop"] = make_response(500);
              }).first.error->id,
              "err_docker");

    // Rename fails: the old container starts again.
    auto [renamed, rf] = fails([](UpdateFixture& f) {
        f.t->answers["POST /v1.43/containers/" + f.id + "/rename?name=web-wolng-old"] = make_response(409);
    });
    EXPECT_EQ(rf.t->requests.back(), "POST /v1.43/containers/" + rf.id + "/start");

    // Create, connect and start fail: rolled back.
    auto [created, cf] =
        fails([](UpdateFixture& f) { f.t->answers["POST /v1.43/containers/create?name=web"] = make_response(400); });
    EXPECT_FALSE(cf.asked("DELETE /v1.43/containers/new1?force=1"));
    EXPECT_TRUE(cf.asked("POST /v1.43/containers/" + cf.id + "/rename?name=web"));
    auto [noid, nf] = fails(
        [](UpdateFixture& f) { f.t->answers["POST /v1.43/containers/create?name=web"] = make_response(201, "{}"); });
    EXPECT_EQ(noid.error->id, "err_docker_response");
    auto [connect, kf] =
        fails([](UpdateFixture& f) { f.t->answers["POST /v1.43/networks/second/connect"] = make_response(404); });
    EXPECT_TRUE(kf.asked("DELETE /v1.43/containers/new1?force=1"));
    auto [start, sf] =
        fails([](UpdateFixture& f) { f.t->answers["POST /v1.43/containers/new1/start"] = make_response(500); });
    EXPECT_EQ(sf.t->requests.back(), "POST /v1.43/containers/" + sf.id + "/start");
}

TEST(DockerUpdate, StoppedContainerAndSupport)
{
    UpdateFixture f;
    auto stopped = response("update/inspect");
    const auto at = stopped.body.find("\"Running\":true");
    ASSERT_NE(at, std::string::npos);
    stopped.body.replace(at, 14, "\"Running\":false");
    f.t->answers["GET " + f.c + "/json"] = stopped;
    EXPECT_EQ(f.run().kind, Outcome::Kind::executed);
    EXPECT_FALSE(f.asked("POST /v1.43/containers/" + f.id + "/stop"));
    EXPECT_FALSE(f.asked("POST /v1.43/containers/new1/start"));
    f.t->answers["POST /v1.43/containers/" + f.id + "/rename?name=web-wolng-old"] = make_response(409);
    EXPECT_EQ(f.run().kind, Outcome::Kind::failed);
    EXPECT_FALSE(f.asked("POST /v1.43/containers/" + f.id + "/start"));
    f.t->answers["POST /v1.43/containers/" + f.id + "/rename?name=web-wolng-old"] = make_response(204);
    f.t->answers["POST /v1.43/containers/create?name=web"] = make_response(400);
    EXPECT_EQ(f.run().kind, Outcome::Kind::failed);
    EXPECT_FALSE(f.asked("POST /v1.43/containers/" + f.id + "/start"));

    DockerBackend b(f.t);
    ASSERT_TRUE(b.list());
    EXPECT_TRUE(b.supports(Machine{"web", "web", {}}, Action::update));
    EXPECT_FALSE(b.supports(Machine{"demo-app-1", "demo-app-1", {}}, Action::update));
    EXPECT_TRUE(b.supports(Machine{"demo-app-1", "demo-app-1", {}}, Action::stop));
}
