// SPDX-License-Identifier: AGPL-3.0-or-later
#include "modules/docker-common/docker_backend.hpp"
#include "modules/docker-common/http.hpp"
#include "modules/docker-compose/docker_compose.hpp"
#include "modules/docker-container/docker_container.hpp"
#include "unit/fakes.hpp"

#include <gtest/gtest.h>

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
    Expected<HttpResponse> request(std::string_view method, const std::string& target) override
    {
        const auto key = std::string(method) + " " + target;
        requests.push_back(key);
        const auto it = answers.find(key);
        if (it == answers.end()) {
            return make_error("err_docker_connect", {"fake", key});
        }
        return it->second;
    }
    std::map<std::string, HttpResponse> answers;
    std::vector<std::string> requests;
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
    EXPECT_EQ(app.depends_on, std::vector<std::string>{"db"});
    EXPECT_EQ((*list)[3].stack_macs, std::vector<Mac>{m("02:42:00:00:00:10")});

    const auto machines = docker_machines(*list, false);
    ASSERT_EQ(machines.size(), 4U);
    EXPECT_EQ(machines[1], (Machine{"web", "web", {m("02:00:00:00:00:21"), m("02:42:ac:12:00:02")}}));
    const auto stacks = docker_machines(*list, true);
    ASSERT_EQ(stacks.size(), 1U);
    EXPECT_EQ(stacks[0], (Machine{"demo", "demo", {m("02:42:00:00:00:10")}}));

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
    EXPECT_EQ((*odd)[1].depends_on, (std::vector<std::string>{"a", "b"}));
    EXPECT_EQ(docker_machines(*odd, false)[1].macs.size(), 1U);
    EXPECT_EQ(docker_machines(*odd, true)[0].macs.size(), 2U);
    for (const auto* bad : {"{}", "[1]", R"([{"Id":"1"}])", R"([{"Names":["/a"]}])", R"([{"Id":"1","Names":[]}])",
                            R"([{"Id":"1","Names":[1]}])", R"([{"Id":"1","Names":["/"]}])"}) {
        EXPECT_EQ(parse_containers(bad).error().id, "err_docker_response") << bad;
    }
}

TEST(Docker, StackOrder)
{
    const auto c = [](std::string name, std::string service, std::vector<std::string> deps) {
        DockerContainer d;
        d.name = std::move(name);
        d.service = std::move(service);
        d.depends_on = std::move(deps);
        return d;
    };
    const auto names = [](const std::vector<DockerContainer>& list) {
        std::vector<std::string> out;
        for (const auto& d : list) {
            out.push_back(d.name);
        }
        return out;
    };
    EXPECT_EQ(names(stack_order({c("web-2", "web", {"db", "cache"}), c("web-1", "web", {"db"}),
                                 c("db-1", "db", {"missing"}), c("cache-1", "cache", {"cache"})})),
              (std::vector<std::string>{"cache-1", "db-1", "web-1", "web-2"}));
    // A cycle does not stop the ordering.
    EXPECT_EQ(names(stack_order({c("b", "b", {"a"}), c("a", "a", {"b"})})), (std::vector<std::string>{"a", "b"}));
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
    DockerBackend b(t, false);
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
    EXPECT_EQ(b.perform(Machine{"gone", "gone", {}}, Action::start).error->id, "err_docker_missing");
    EXPECT_EQ(b.perform(web, Action::restart).error->id, "err_docker_connect");
    EXPECT_EQ(*b.state(web), "running");
    EXPECT_EQ(b.state(Machine{"gone", "", {}}).error().id, "err_docker_missing");
}

TEST(Docker, BackendStacks)
{
    auto t = recorded_daemon();
    const std::string app = "POST /v1.43/containers/" + parse_containers(response("containers").body)->at(2).id;
    const std::string db = "POST /v1.43/containers/" + parse_containers(response("containers").body)->at(3).id;
    t->answers[app + "/restart"] = make_response(204);
    t->answers[db + "/restart"] = make_response(204);
    t->answers[db + "/stop"] = make_response(204);
    t->answers[app + "/stop"] = make_response(500, R"({"message":"broken"})");
    DockerBackend b(t, true);
    const auto list = b.list();
    ASSERT_EQ(list->size(), 1U);
    const Machine demo{"demo", "demo", {}};
    EXPECT_EQ(*b.state(demo), "running (2/2)");
    EXPECT_EQ(b.perform(demo, Action::start).state, "running");
    t->requests.clear();
    EXPECT_EQ(b.perform(demo, Action::restart).kind, Outcome::Kind::executed);
    EXPECT_EQ(t->requests[1], db + "/restart"); // db before app (depends_on)
    EXPECT_EQ(t->requests[2], app + "/restart");
    t->requests.clear();
    const auto failed = b.perform(demo, Action::shutdown);
    EXPECT_EQ(t->requests[1], app + "/stop"); // reverse order
    EXPECT_EQ(t->requests[2], db + "/stop");
    EXPECT_EQ(failed.error->id, "err_docker_stack");
    EXPECT_EQ(failed.error->args, (std::vector<std::string>{"demo-app-1", "500 broken"}));
    EXPECT_EQ(b.perform(Machine{"none", "", {}}, Action::start).error->id, "err_docker_missing");
    EXPECT_EQ(b.state(Machine{"none", "", {}}).error().id, "err_docker_missing");

    // A partly running stack: start only starts the stopped containers.
    auto partly = std::make_shared<FakeTransport>();
    partly->answers["GET /version"] = response("version");
    partly->answers[list_path] = make_response(200, R"([
        {"Id":"1","Names":["/p-a-1"],"State":"running","Labels":{"com.docker.compose.project":"p"}},
        {"Id":"2","Names":["/p-b-1"],"State":"exited","Labels":{"com.docker.compose.project":"p"}}])");
    partly->answers["POST /v1.43/containers/2/start"] = make_response(204);
    DockerBackend p(partly, true);
    EXPECT_EQ(p.perform(Machine{"p", "p", {}}, Action::start).kind, Outcome::Kind::executed);
    EXPECT_EQ(partly->requests.back(), "POST /v1.43/containers/2/start");
    partly->answers[list_path] = make_response(200, R"([
        {"Id":"2","Names":["/p-b-1"],"State":"exited","Labels":{"com.docker.compose.project":"p"}}])");
    EXPECT_EQ(p.perform(Machine{"p", "p", {}}, Action::stop).state, "exited");
    EXPECT_EQ(*p.state(Machine{"p", "", {}}), "exited");
}

TEST(Docker, BackendErrors)
{
    auto t = std::make_shared<FakeTransport>();
    DockerBackend b(t, false);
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
