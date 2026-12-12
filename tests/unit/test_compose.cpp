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
#include "modules/docker-compose/docker_compose.hpp"
#include "unit/fakes.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

using namespace wolng;

namespace {

namespace fs = std::filesystem;

class Transport : public DockerTransport {
public:
    Expected<HttpResponse> request(std::string_view method, const std::string& target, const std::string&) override
    {
        const auto key = std::string(method) + " " + target;
        const auto it = answers.find(key);
        if (it == answers.end()) {
            return make_error("err_docker_connect", {"fake", key});
        }
        return it->second;
    }
    std::map<std::string, HttpResponse> answers;
};

class Cli : public ComposeCli {
public:
    const std::string& program() const override { return name; }
    ProcessResult run(const std::vector<std::string>& args, std::chrono::seconds timeout) override
    {
        std::string key;
        for (const auto& a : args) {
            key += (key.empty() ? "" : " ") + a;
        }
        calls.push_back(key);
        timeouts.push_back(timeout);
        const auto it = answers.find(key);
        if (it == answers.end()) {
            ProcessResult r;
            r.exit_code = 1;
            r.err = "unknown call\nmore";
            return r;
        }
        return it->second;
    }
    std::string name = "docker";
    std::map<std::string, ProcessResult> answers;
    std::vector<std::string> calls;
    std::vector<std::chrono::seconds> timeouts;
};

ProcessResult out(std::string text)
{
    ProcessResult r;
    r.exit_code = 0;
    r.out = std::move(text);
    return r;
}

Mac m(const char* text)
{
    return *parse_mac(text);
}

const std::string version_path = "GET /version";
const std::string list_path = "GET /v1.43/containers/json?all=1";
const std::string version_json = R"({"ApiVersion":"1.47","MinAPIVersion":"1.24"})";

std::string container(const std::string& id, const std::string& project, const std::string& service,
                      const std::string& state, const std::string& dir = {})
{
    std::string labels =
        R"("com.docker.compose.project":")" + project + R"(","com.docker.compose.service":")" + service + "\"";
    if (!dir.empty()) {
        std::string escaped;
        for (const char ch : dir) {
            escaped += ch == '\\' ? std::string(2, ch) : std::string(1, ch);
        }
        labels += R"(,"com.docker.compose.project.working_dir":")" + escaped + "\"";
    }
    return R"({"Id":")" + id + R"(","Names":["/)" + id + R"("],"State":")" + state + R"(","Labels":{)" + labels + "}}";
}

std::string config_json(const std::string& name, const std::string& mac)
{
    return R"({"name":")" + name + R"(","services":{"app":{"labels":{"de.mo2000.wolng.stack.mac":")" + mac +
           R"("}},"db":{"image":"x"}}})";
}

struct TempDir {
    fs::path path = fs::temp_directory_path() /
                    ("wolng-compose-" + std::to_string(::testing::UnitTest::GetInstance()->random_seed()) + "-" +
                     ::testing::UnitTest::GetInstance()->current_test_info()->name());
    TempDir()
    {
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempDir() { fs::remove_all(path); }
    std::string str() const { return path.string(); }
    void stack(const std::string& name, const char* file = "compose.yaml") const
    {
        fs::create_directories(path / name);
        std::ofstream(path / name / file) << "services: {}\n";
    }
};

struct Fixture {
    std::shared_ptr<Transport> transport = std::make_shared<Transport>();
    std::shared_ptr<Cli> cli = std::make_shared<Cli>();
    std::vector<std::pair<std::string, std::string>> reports;
    ComposeReport report = [this](const std::string& d, const Error& e) { reports.emplace_back(d, e.id); };

    Fixture()
    {
        transport->answers[version_path] = HttpResponse{200, version_json};
        transport->answers[list_path] = HttpResponse{200, "[]"};
        cli->answers["version --short"] = out("2.29.1\n");
    }
    ComposeBackend backend(std::vector<std::string> stacks = {})
    {
        return ComposeBackend(transport, cli, std::move(stacks), std::chrono::seconds(7), std::chrono::seconds(70),
                              report);
    }
    void config(const std::string& dir, ProcessResult r)
    {
        cli->answers["--project-directory " + dir + " config --format json"] = std::move(r);
    }
};

} // namespace

TEST(Compose, Config)
{
    const auto p = parse_compose_config(config_json("demo", "02:00:00:00:00:31, bad,02:00:00:00:00:31"), "/d");
    ASSERT_TRUE(p);
    EXPECT_EQ(p->name, "demo");
    EXPECT_EQ(p->directory, "/d");
    EXPECT_EQ(p->services, (std::vector<std::string>{"app", "db"}));
    EXPECT_EQ(p->macs, std::vector<Mac>{m("02:00:00:00:00:31")});
    const auto list = parse_compose_config(
        R"({"name":"l","services":{"a":{"labels":["x=y",1,"de.mo2000.wolng.stack.mac=02:00:00:00:00:32"]},
            "b":{"labels":{"de.mo2000.wolng.stack.mac":5}},"c":{"labels":"odd"},"d":null}})",
        "/l");
    ASSERT_TRUE(list);
    EXPECT_EQ(list->macs, std::vector<Mac>{m("02:00:00:00:00:32")});
    EXPECT_EQ(list->services.size(), 4U);
    for (const auto* bad :
         {"[]", "{}", R"({"name":1})", R"({"name":""})", R"({"name":"x"})", R"({"name":"x","services":[]})"}) {
        EXPECT_EQ(parse_compose_config(bad, "/b").error().id, "err_compose_response") << bad;
    }
}

TEST(Compose, Version)
{
    EXPECT_EQ(compose_version_ok("2.29.1\n"), true);
    EXPECT_EQ(compose_version_ok("v2.20.0"), true);
    EXPECT_EQ(compose_version_ok("V3.0"), true);
    EXPECT_EQ(compose_version_ok("2.30-desktop.1"), true);
    EXPECT_EQ(compose_version_ok("2.19.9"), false);
    EXPECT_EQ(compose_version_ok("1.29.2"), false);
    EXPECT_FALSE(compose_version_ok("2"));
    EXPECT_FALSE(compose_version_ok("x.20"));
    EXPECT_FALSE(compose_version_ok("2.x"));
    EXPECT_FALSE(compose_version_ok(""));
}

TEST(Compose, Wildcards)
{
    EXPECT_TRUE(wildcard_match("*", ""));
    EXPECT_TRUE(wildcard_match("app-*", "app-web"));
    EXPECT_TRUE(wildcard_match("a?c", "abc"));
    EXPECT_TRUE(wildcard_match("*b*d", "abcbd"));
    EXPECT_TRUE(wildcard_match("**", "x"));
    EXPECT_FALSE(wildcard_match("a?c", "ac"));
    EXPECT_FALSE(wildcard_match("app-*", "web"));
    EXPECT_FALSE(wildcard_match("abc", "abcd"));
    EXPECT_FALSE(wildcard_match("*x", "abc"));
#if defined(_WIN32)
    EXPECT_TRUE(wildcard_match("App*", "app1"));
#else
    EXPECT_FALSE(wildcard_match("App*", "app1"));
#endif
}

TEST(Compose, Directories)
{
    TempDir t;
    t.stack("app-a");
    t.stack("app-b", "docker-compose.yml");
    t.stack("other");
    fs::create_directories(t.path / "app-empty");
    std::ofstream(t.path / "app-file") << "x";
    const auto sep = std::string(1, static_cast<char>(fs::path::preferred_separator));
    EXPECT_EQ(*stack_directories(t.str() + sep + "app-*"),
              (std::vector<std::string>{t.str() + sep + "app-a", t.str() + sep + "app-b"}));
    EXPECT_EQ(*stack_directories(t.str() + sep + "other" + sep), std::vector<std::string>{t.str() + sep + "other"});
    EXPECT_TRUE(stack_directories(t.str() + sep + "app-empty")->empty());
    EXPECT_TRUE(stack_directories(t.str() + sep + "missing" + sep + "*")->empty());
    EXPECT_EQ(stack_directories(t.str() + sep + "*" + sep + "x").error().id, "err_compose_pattern");
}

TEST(Compose, List)
{
    TempDir t;
    t.stack("one");
    t.stack("two");
    t.stack("three");
    t.stack("four");
    const auto sep = std::string(1, static_cast<char>(fs::path::preferred_separator));
    const auto dir = [&](const char* name) { return t.str() + sep + name; };
    Fixture f;
    f.transport->answers[list_path] = HttpResponse{200, "[" + container("1", "demo", "app", "running", "/demo") + "," +
                                                            container("2", "x", "app", "running") + "," +
                                                            container("3", "one", "app", "exited", dir("one")) + "]"};
    f.config("/demo", out(config_json("demo", "02:00:00:00:00:41")));
    f.config(dir("one"), out(config_json("one", "02:00:00:00:00:42")));
    f.config(dir("two"), out(config_json("one", "02:00:00:00:00:43")));
    ProcessResult failing;
    failing.exit_code = 15;
    failing.err = "no such file\n";
    f.config(dir("three"), failing);
    f.config(dir("four"), out(R"({"name":"four","services":{}})"));
    auto b = f.backend({dir("*"), dir("x") + sep + "*" + sep + "y"});
    const auto list = b.list();
    ASSERT_TRUE(list) << list.error().id;
    EXPECT_EQ(*list, (std::vector<Machine>{Machine{"one", "one", {m("02:00:00:00:00:42")}},
                                           Machine{"demo", "demo", {m("02:00:00:00:00:41")}}}));
    std::map<std::string, std::string> reports(f.reports.begin(), f.reports.end());
    EXPECT_EQ(reports.size(), 3U);
    EXPECT_EQ(reports[dir("x") + sep + "*" + sep + "y"], "err_compose_pattern");
    EXPECT_EQ(reports[dir("three")], "err_process_exit");
    EXPECT_EQ(reports[dir("two")], "err_compose_duplicate");
    EXPECT_EQ(f.cli->timeouts.front(), std::chrono::seconds(7));

    f.reports.clear();
    f.config(dir("three"), out("not json"));
    ASSERT_TRUE(b.list());
    EXPECT_NE(std::find(f.reports.begin(), f.reports.end(),
                        std::make_pair(dir("three"), std::string("err_compose_response"))),
              f.reports.end());
}

TEST(Compose, ListErrors)
{
    Fixture f;
    auto b = f.backend();
    ProcessResult r;
    r.start_error = make_error("err_process_start", {"docker", "missing"});
    f.cli->answers["version --short"] = r;
    EXPECT_EQ(b.list().error().id, "err_process_start");
    r = ProcessResult{};
    r.timed_out = true;
    f.cli->answers["version --short"] = r;
    EXPECT_EQ(b.list().error().id, "err_process_timeout");
    f.cli->answers.erase("version --short");
    EXPECT_EQ(b.list().error().args, (std::vector<std::string>{"docker", "1", "unknown call"}));
    f.cli->answers["version --short"] = out("2.19.0\n");
    EXPECT_EQ(b.list().error().args, (std::vector<std::string>{"2.19.0", "2.20"}));
    f.cli->answers["version --short"] = out("");
    EXPECT_EQ(b.list().error().id, "err_compose_version");
    f.cli->answers["version --short"] = out("2.20.0");
    f.transport->answers.erase(version_path);
    EXPECT_EQ(b.list().error().id, "err_docker_connect");
    f.transport->answers[version_path] = HttpResponse{200, version_json};
    f.transport->answers[list_path] = HttpResponse{500, R"({"message":"down"})"};
    EXPECT_EQ(b.list().error().id, "err_docker");
}

TEST(Compose, Perform)
{
    Fixture f;
    f.transport->answers[list_path] = HttpResponse{200, "[" + container("1", "demo", "app", "running", "/demo") + "," +
                                                            container("2", "demo", "db", "exited", "/demo") + "]"};
    f.config("/demo", out(config_json("demo", "02:00:00:00:00:41")));
    const std::string base = "--project-directory /demo --project-name demo ";
    for (const auto* c : {"up -d", "stop", "kill", "restart --timeout 0", "restart"}) {
        f.cli->answers[base + c] = out("done");
    }
    auto b = f.backend();
    const Machine demo{"demo", "demo", {}};
    // Not scanned yet: scanned on demand.
    const auto started = b.perform(demo, Action::start);
    EXPECT_EQ(started.kind, Outcome::Kind::executed);
    EXPECT_EQ(started.out, "done");
    EXPECT_EQ(f.cli->calls.back(), base + "up -d");
    const std::pair<Action, const char*> actions[] = {{Action::shutdown, "stop"},
                                                      {Action::shutdown_now, "stop"},
                                                      {Action::stop, "kill"},
                                                      {Action::reset, "restart --timeout 0"},
                                                      {Action::restart, "restart"}};
    for (const auto& [action, command] : actions) {
        EXPECT_EQ(b.perform(demo, action).kind, Outcome::Kind::executed);
        EXPECT_EQ(f.cli->calls.back(), base + command);
    }

    // COMP-5
    f.transport->answers[list_path] = HttpResponse{200, "[" + container("1", "demo", "app", "running") + "," +
                                                            container("2", "demo", "db", "running") + "]"};
    EXPECT_EQ(b.perform(demo, Action::start).state, "running");
    f.transport->answers[list_path] = HttpResponse{200, "[" + container("1", "demo", "app", "exited") + "]"};
    EXPECT_EQ(b.perform(demo, Action::shutdown).state, "exited");
    f.transport->answers[list_path] = HttpResponse{200, "[]"};
    EXPECT_EQ(b.perform(demo, Action::stop).state, "down");

    ProcessResult slow;
    slow.timed_out = true;
    slow.err = "partial";
    f.cli->answers[base + "up -d"] = slow;
    const auto failed = b.perform(demo, Action::start);
    EXPECT_EQ(failed.error->id, "err_process_timeout");
    EXPECT_EQ(failed.reason, "timeout");
    EXPECT_EQ(failed.err, "partial");
    f.cli->answers.erase(base + "up -d");
    const auto exited = b.perform(demo, Action::start);
    EXPECT_EQ(exited.error->id, "err_process_exit");
    EXPECT_EQ(exited.reason, "");

    // The project is known, the version check fails: COMP-5 needs the Engine API.
    f.transport->answers[version_path] = HttpResponse{200, R"({"ApiVersion":"1.40","MinAPIVersion":"1.12"})"};
    EXPECT_FALSE(b.list());
    EXPECT_EQ(b.perform(demo, Action::start).error->id, "err_docker_api_old");
    f.transport->answers[version_path] = HttpResponse{200, version_json};
    f.transport->answers[list_path] = HttpResponse{500, "x"};
    EXPECT_EQ(b.perform(demo, Action::start).error->id, "err_docker");
    EXPECT_EQ(b.perform(Machine{"gone", "gone", {}}, Action::start).error->id, "err_docker");
    f.transport->answers[list_path] = HttpResponse{200, "[]"};
    EXPECT_EQ(b.perform(Machine{"gone", "gone", {}}, Action::start).error->id, "err_compose_missing");
}

TEST(Compose, State)
{
    Fixture f;
    auto b = f.backend();
    const Machine demo{"demo", "demo", {}};
    EXPECT_EQ(*b.state(demo), "down");
    f.transport->answers[list_path] = HttpResponse{200, "[" + container("1", "demo", "app", "running") + "," +
                                                            container("2", "demo", "db", "exited") + "," +
                                                            container("3", "other", "db", "running") + "]"};
    EXPECT_EQ(*b.state(demo), "running (1/2)");
    f.transport->answers[list_path] = HttpResponse{200, "[" + container("2", "demo", "db", "exited") + "]"};
    EXPECT_EQ(*b.state(demo), "exited");
    f.transport->answers[list_path] = HttpResponse{500, "x"};
    EXPECT_EQ(b.state(demo).error().id, "err_docker");
    f.transport->answers.erase(version_path);
    EXPECT_EQ(f.backend().state(demo).error().id, "err_docker_connect");
}

TEST(Compose, ReportAndHost)
{
    test::FakeModuleHost host;
    compose_report(host)("/srv/x", make_error("err_compose_duplicate", {"x", "/srv/y"}));
    EXPECT_EQ(host.sink.count("stack_invalid"), 0U);
    host.event_loop.run_posted();
    const auto* e = host.sink.last("stack_invalid");
    ASSERT_NE(e, nullptr);
    EXPECT_EQ(e->level, Level::warn);
#if defined(_WIN32)
    EXPECT_EQ(docker_host(R"(\\.\pipe\docker_engine)"), "npipe:////./pipe/docker_engine");
#else
    EXPECT_EQ(docker_host("/var/run/docker.sock"), "unix:///var/run/docker.sock");
#endif
}

TEST(Compose, LoopCli)
{
#if defined(_WIN32)
    auto cli = make_compose_cli({"cmd.exe", "/c", "echo %WOLNG_COMPOSE%"}, {"WOLNG_COMPOSE=yes"});
    const std::string expected = "yes\r\n";
#else
    auto cli = make_compose_cli({"sh", "-c", "echo $WOLNG_COMPOSE"}, {"WOLNG_COMPOSE=yes"});
    const std::string expected = "yes\n";
#endif
    EXPECT_EQ(cli->run({}, std::chrono::seconds(10)).out, expected);
    EXPECT_FALSE(cli->program().empty());
    auto missing = make_compose_cli({"wolng-no-such-program"}, {});
    EXPECT_TRUE(missing->run({"x"}, std::chrono::seconds(10)).start_error);
}

TEST(Compose, Update)
{
    Fixture f;
    f.transport->answers[list_path] = HttpResponse{200, "[" + container("1", "demo", "app", "exited", "/demo") + "]"};
    f.config("/demo", out(config_json("demo", "02:00:00:00:00:41")));
    const std::string base = "--project-directory /demo --project-name demo ";
    f.cli->answers[base + "pull"] = out("pulled ");
    f.cli->answers[base + "up -d"] = out("up");
    auto b = f.backend();
    const Machine demo{"demo", "demo", {}};
    EXPECT_TRUE(b.supports(demo, Action::update));
    // No state check (UPD-3): the stack is stopped and is updated anyway.
    const auto updated = b.perform(demo, Action::update);
    EXPECT_EQ(updated.kind, Outcome::Kind::executed);
    EXPECT_EQ(updated.out, "pulled up");
    EXPECT_EQ(f.cli->calls[f.cli->calls.size() - 2], base + "pull");
    EXPECT_EQ(f.cli->calls.back(), base + "up -d");
    EXPECT_EQ(f.cli->timeouts.back(), std::chrono::seconds(70));
    f.cli->answers.erase(base + "pull");
    EXPECT_EQ(b.perform(demo, Action::update).error->id, "err_process_exit");
    EXPECT_EQ(f.cli->calls.back(), base + "pull");
}
