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

#include "service/cli.hpp"
#include "service/daemon.hpp"
#include "unit/fakes.hpp"

#include <gtest/gtest.h>

#include <sstream>

using namespace wolng;
using namespace wolng::test;

namespace {

struct Cli : ::testing::Test {
    FakeStore store;
    std::ostringstream out;
    std::ostringstream err;
    ServiceCliEnv env;
    bool admin = true;
    std::optional<RunOptions> ran;
    std::string stdin_text;

    std::vector<ModuleInfo> modules{{"docker-container", "1.0", std::nullopt},
                                    {"host", "1.0", std::nullopt},
                                    {"libvirt", "0.9", make_error("err_x")},
                                    {"relay", "1.0", std::nullopt}};
    std::vector<ModuleListing> listings{
        {"host", std::nullopt, {{Target{"host", "my host", {Mac{2, 0, 0, 0, 0, 1}}}, "-"}}}};
    int scans = 0;
    std::uint32_t ttl = 0;
    std::size_t secrets_seen = 0;

    void SetUp() override
    {
        env = ServiceCliEnv{};
        env.make_store = [this](const std::string&) { return std::unique_ptr<ServiceStore>(new Proxy(store)); };
        env.is_admin = [this] { return admin; };
        env.random = [](std::span<std::uint8_t> b) {
            for (std::size_t i = 0; i < b.size(); ++i) {
                b[i] = static_cast<std::uint8_t>(i);
            }
        };
        env.host_name = [] { return std::string("my host"); };
        env.modules = [this] { return modules; };
        env.scan = [this](const ServiceConfig& c, const SecretMap& s) {
            ++scans;
            ttl = c.cache_ttl;
            secrets_seen = s.size();
            return listings;
        };
        env.read_stdin = [this] { return stdin_text; };
        env.run = [this](const RunOptions& o) {
            ran = o;
            return 0;
        };
        env.service = [] { return 7; };
        env.out = &out;
        env.err = &err;
    }

    // Forwards to the fixture's store so changes persist between commands.
    class Proxy : public ServiceStore {
    public:
        explicit Proxy(FakeStore& s) : s_(s) {}
        std::string describe() const override { return s_.describe(); }
        Status check_trust() override { return s_.check_trust(); }
        Expected<IniParse> read_config() override { return s_.read_config(); }
        Status set_config(const SectionInfo& a, const std::string& b, const KeyInfo& c, const std::string& n,
                          const std::vector<std::string>& d) override
        {
            return s_.set_config(a, b, c, n, d);
        }
        Expected<IniParse> read_targets() override { return s_.read_targets(); }
        Status write_targets(const TargetMap& t) override { return s_.write_targets(t); }
        Expected<IniParse> read_keys() override { return s_.read_keys(); }
        Status write_keys(const KeyMap& k) override { return s_.write_keys(k); }
        Expected<IniParse> read_secrets() override { return s_.read_secrets(); }
        Status write_secrets(const SecretMap& s) override { return s_.write_secrets(s); }
        Status watch(EventLoop& l, std::function<void()> f) override { return s_.watch(l, std::move(f)); }

    private:
        FakeStore& s_;
    };

    int run(std::vector<std::string> args)
    {
        out.str({});
        err.str({});
        return service_cli(args, env);
    }
};

} // namespace

TEST_F(Cli, HelpVersionUsage)
{
    EXPECT_EQ(run({"help"}), 0);
    EXPECT_NE(out.str().find("Usage: wolngd"), std::string::npos);
    EXPECT_EQ(run({"-h"}), 0);
    EXPECT_EQ(run({"--help"}), 0);
    EXPECT_EQ(run({"version"}), 0);
    EXPECT_EQ(out.str().rfind("wolngd ", 0), 0U);
    EXPECT_EQ(run({}), 2);
    EXPECT_EQ(run({"help", "x"}), 2);
    EXPECT_EQ(run({"bogus"}), 2);
    EXPECT_NE(err.str().find("wolngd help"), std::string::npos);
}

TEST_F(Cli, NeedsAdmin)
{
    admin = false;
    EXPECT_EQ(run({"key", "list"}), 1);
    EXPECT_NE(err.str().find("administrator"), std::string::npos);
    EXPECT_EQ(run({"version"}), 0);
}

TEST_F(Cli, RunAndService)
{
    EXPECT_EQ(run({"run", "-config", "/tmp/x.conf", "-log-level", "debug"}), 0);
    ASSERT_TRUE(ran);
    EXPECT_EQ(ran->config_file, "/tmp/x.conf");
    EXPECT_EQ(ran->level, Level::debug);
    EXPECT_EQ(run({"run", "-log-level", "loud"}), 2);
    EXPECT_EQ(run({"run", "-log-level"}), 2);
    EXPECT_EQ(run({"run", "extra"}), 2);
    env.config_option = false;
    EXPECT_EQ(run({"run", "-config", "x"}), 2);
    EXPECT_EQ(run({"service"}), 7);
    EXPECT_EQ(run({"service", "x"}), 2);
}

TEST_F(Cli, ConfigCheckShowSet)
{
    EXPECT_EQ(run({"config", "check"}), 0);
    EXPECT_EQ(run({"config", "show"}), 0);
    EXPECT_NE(out.str().find("[relay]"), std::string::npos);
    EXPECT_EQ(run({"config", "set", "general", "listen", "9, 40000 @ eth0,"}), 0);
    EXPECT_EQ(store.config, "[general]\nlisten = 9\nlisten = 40000 @ eth0\n");
    EXPECT_EQ(run({"config", "set", "mac 02:00:00:00:00:05", "shutdown_delay", "5"}), 0);
    EXPECT_EQ(run({"config", "set", "mac", "02-00-00-00-00-06", "restart_delay", "6"}), 0);
    EXPECT_NE(store.config.find("[mac 02:00:00:00:00:06]\nrestart_delay = 6"), std::string::npos);
    EXPECT_EQ(run({"config", "set", "general", "listen", ""}), 0);
    EXPECT_EQ(run({"config", "set", "relay", "protect_mode", "include"}), 0);
    EXPECT_EQ(run({"config", "check"}), 1);
    EXPECT_EQ(run({"config", "set", "relay", "protect", "02:00:00:00:00:01"}), 0);
    EXPECT_EQ(run({"config", "check"}), 0);
    EXPECT_EQ(run({"config", "set", "general", "totp_window", "99"}), 1);
    EXPECT_NE(err.str().find("out of range"), std::string::npos);
    EXPECT_EQ(run({"config", "set", "general", "nope", "1"}), 1);
    EXPECT_EQ(run({"config", "set", "nope", "x", "1"}), 1);
    EXPECT_EQ(run({"config", "set", "mac", "listen", "1"}), 1);
    EXPECT_EQ(run({"config", "set", "general x", "listen", "1"}), 1);
    EXPECT_EQ(run({"config", "set", "general", "listen"}), 2);
    EXPECT_EQ(run({"config", "check", "x"}), 2);
    EXPECT_EQ(run({"config", "show", "x"}), 2);
    EXPECT_EQ(run({"config", "frob"}), 2);
    EXPECT_EQ(run({"config"}), 2);
    store.fail_write = true;
    EXPECT_EQ(run({"config", "set", "general", "rebind", "no"}), 1);
    store.fail_write = false;

    store.config = "[general]\nfoo = 1\n";
    EXPECT_EQ(run({"config", "check"}), 1);
    EXPECT_EQ(run({"config", "show"}), 1);
    store.untrusted = true;
    EXPECT_EQ(run({"config", "check"}), 1);
    store.untrusted = false;
    store.fail_read = true;
    EXPECT_EQ(run({"config", "check"}), 1);
}

TEST_F(Cli, Keys)
{
    EXPECT_EQ(run({"key", "generate", "5", "-comment", "phone"}), 0);
    const auto b32 = "AAAQEAYEAUDAOCAJBIFQYDIOB4IBCEQT";
    EXPECT_EQ(out.str(), std::string(b32) + "\notpauth://totp/WOLng:my%20host-5?secret=" + b32 +
                             "&issuer=WOLng&algorithm=SHA1&digits=6&period=30\n");
    EXPECT_EQ(run({"key", "generate", "5"}), 1);
    EXPECT_EQ(run({"key", "generate", "5", "-force"}), 0);
    EXPECT_EQ(run({"key", "list"}), 0);
    EXPECT_EQ(out.str(), "5\tphone\n");
    EXPECT_EQ(run({"key", "show", "5"}), 0);
    EXPECT_EQ(out.str(), std::string(b32) + "\n");
    EXPECT_EQ(run({"key", "set", "6", "MFRGGZDFMZTWQ2LK"}), 0);
    stdin_text = " MFRGGZDFMZTWQ2LL \n";
    EXPECT_EQ(run({"key", "set", "6", "-"}), 0);
    EXPECT_EQ(run({"key", "show", "6"}), 0);
    EXPECT_EQ(out.str(), "MFRGGZDFMZTWQ2LL\n");
    EXPECT_EQ(run({"key", "set", "6", "short"}), 1);
    EXPECT_EQ(run({"key", "show", "9"}), 1);
    EXPECT_EQ(run({"key", "show", "0"}), 2);
    EXPECT_EQ(run({"key", "show"}), 2);
    EXPECT_EQ(run({"key", "show", "5", "-x"}), 2);
    EXPECT_EQ(run({"key", "frob", "5"}), 2);
    EXPECT_EQ(run({"key", "list", "x"}), 2);

    EXPECT_EQ(run({"target", "grant", "02:00:00:00:00:07", "6"}), 0);
    EXPECT_EQ(run({"key", "delete", "6"}), 1);
    EXPECT_NE(err.str().find("02:00:00:00:00:07"), std::string::npos);
    EXPECT_EQ(run({"key", "delete", "6", "-force"}), 0);
    EXPECT_EQ(store.targets, "[target 02:00:00:00:00:07]\nstart_without_totp = no\n");
    EXPECT_EQ(run({"key", "delete", "5"}), 0);
    EXPECT_EQ(store.keys, "");

    store.fail_write_keys = true;
    EXPECT_EQ(run({"key", "generate", "8"}), 1);
    EXPECT_EQ(run({"key", "delete", "8"}), 1);
    store.fail_write_keys = false;
    store.keys = "[key 8]\nsecret = MFRGGZDFMZTWQ2LK\n";
    store.targets = "[target host]\nkeyids = 8\n";
    store.fail_write = true;
    EXPECT_EQ(run({"key", "delete", "8", "-force"}), 1);
    store.fail_write = false;
    store.fail_write_keys = true;
    EXPECT_EQ(run({"key", "delete", "8"}), 1);
    store.fail_write_keys = false;
    store.keys = "bad";
    EXPECT_EQ(run({"key", "list"}), 1);
    EXPECT_EQ(run({"key", "show", "8"}), 1);
}

TEST_F(Cli, Targets)
{
    store.keys = "[key 1]\nsecret = MFRGGZDFMZTWQ2LK\n[key 2]\nsecret = MFRGGZDFMZTWQ2LK\n";
    EXPECT_EQ(run({"target", "grant", "HOST", "1", "2", "1"}), 0);
    EXPECT_EQ(run({"target", "grant", "aa-bb-cc-dd-ee-ff", "1"}), 0);
    EXPECT_EQ(run({"target", "start-without-totp", "host", "yes"}), 0);
    EXPECT_EQ(run({"target", "list"}), 0);
    EXPECT_EQ(out.str(), "AA:BB:CC:DD:EE:FF\tAA:BB:CC:DD:EE:FF\tAA:BB:CC:DD:EE:FF\t1\tno\tok\n"
                         "host\tmy host\t02:00:00:00:00:01\t1,2\tyes\tok\n");
    EXPECT_EQ(run({"target", "revoke", "host", "1"}), 0);
    EXPECT_EQ(run({"target", "grant", "host", "3"}), 1);
    EXPECT_EQ(run({"target", "grant", "nas", "1"}), 1);
    EXPECT_EQ(run({"target", "grant", "host"}), 2);
    EXPECT_EQ(run({"target", "grant", "host", "x"}), 2);
    EXPECT_EQ(run({"target", "start-without-totp", "host", "maybe"}), 2);
    EXPECT_EQ(run({"target", "frob", "host"}), 2);
    EXPECT_EQ(run({"target", "remove", "aa:bb:cc:dd:ee:ff"}), 0);
    EXPECT_EQ(run({"target", "remove", "host"}), 0);
    EXPECT_EQ(run({"target", "remove", "host"}), 1);
    EXPECT_EQ(run({"target", "remove", "docker:x"}), 1);
    EXPECT_EQ(store.targets, "");

    store.targets = "[target docker:gone]\n";
    EXPECT_EQ(run({"target", "list"}), 0);
    EXPECT_EQ(out.str(), "docker:gone\t-\t-\t-\tno\tmissing\n");
    store.fail_write = true;
    EXPECT_EQ(run({"target", "remove", "docker:gone"}), 1);
    EXPECT_EQ(run({"target", "start-without-totp", "host", "no"}), 1);
    store.fail_write = false;
    store.targets = "bad";
    EXPECT_EQ(run({"target", "list"}), 1);
}

TEST(CliHelpers, OtpauthUri)
{
    EXPECT_EQ(otpauth_uri("a.b_c", 3, "X"),
              "otpauth://totp/WOLng:a.b_c-3?secret=X&issuer=WOLng&algorithm=SHA1&digits=6&period=30");
}

TEST_F(Cli, WithoutRelay)
{
    modules.pop_back();
    store.keys = "[key 1]\nsecret = MFRGGZDFMZTWQ2LK\n";
    EXPECT_EQ(run({"target", "grant", "aa-bb-cc-dd-ee-ff", "1"}), 1);
    EXPECT_EQ(run({"target", "grant", "my host", "1"}), 0);
    EXPECT_EQ(run({"target", "grant", "02:00:00:00:00:01", "1"}), 0); // the MAC of the host
}

TEST_F(Cli, ScanAndResolve)
{
    listings = {{"libvirt",
                 std::nullopt,
                 {{Target{"libvirt:0f1e", "web", {Mac{2, 0, 0, 0, 0, 7}}}, "running"},
                  {Target{"libvirt:aa", "db", {}}, "shutoff"}}},
                {"docker-container", std::nullopt, {{Target{"docker:web", "web", {Mac{2, 0, 0, 0, 0, 8}}}, "exited"}}},
                {"docker-compose", make_error("err_docker_connect", {"/s", "gone"}), {}},
                {"host", std::nullopt, {{Target{"host", "my host", {Mac{2, 0, 0, 0, 0, 1}}}, "-"}}}};
    store.config = "[machines]\ncache_ttl = 3\n";
    store.secrets = "[secret api]\nvalue = x\n";
    EXPECT_EQ(run({"target", "scan"}), 0);
    EXPECT_EQ(ttl, 3U);
    EXPECT_EQ(secrets_seen, 1U);
    EXPECT_EQ(out.str(),
              "libvirt\tok\ndocker-container\tok\ndocker-compose\tunavailable\tDocker at /s: gone\nhost\tok\n"
              "libvirt:0f1e\tweb\t02:00:00:00:00:07\trunning\nlibvirt:aa\tdb\t-\tshutoff\n"
              "docker:web\tweb\t02:00:00:00:00:08\texited\nhost\tmy host\t02:00:00:00:00:01\t-\n");
    EXPECT_EQ(run({"target", "scan", "x"}), 2);

    store.keys = "[key 1]\nsecret = MFRGGZDFMZTWQ2LK\n";
    scans = 0;
    EXPECT_EQ(run({"target", "grant", "web", "1"}), 1);
    EXPECT_NE(err.str().find("libvirt:0f1e, docker:web"), std::string::npos);
    EXPECT_EQ(run({"target", "grant", "docker:web", "1"}), 0);
    EXPECT_EQ(run({"target", "grant", "libvirt:WEB", "1"}), 1);
    EXPECT_EQ(run({"target", "grant", "0F1E", "1"}), 0);
    EXPECT_EQ(run({"target", "grant", "02-00-00-00-00-08", "1"}), 0);
    EXPECT_EQ(run({"target", "grant", "db", "1"}), 0);
    EXPECT_EQ(run({"target", "grant", "nothing", "1"}), 1);
    EXPECT_EQ(run({"target", "grant", "02:00:00:00:00:99", "1"}), 0); // relay target (RL-5)
    EXPECT_EQ(run({"target", "grant", "host", "1"}), 0);
    store.targets += "[target compose:gone]\nkeyids = 1\n";
    EXPECT_EQ(run({"target", "list"}), 0);
    EXPECT_EQ(out.str(), "02:00:00:00:00:99\t02:00:00:00:00:99\t02:00:00:00:00:99\t1\tno\tok\n"
                         "compose:gone\t-\t-\t1\tno\tmissing\n"
                         "docker:web\tweb\t02:00:00:00:00:08\t1\tno\tok\n"
                         "host\tmy host\t02:00:00:00:00:01\t1\tno\tok\n"
                         "libvirt:0f1e\tweb\t02:00:00:00:00:07\t1\tno\tok\n"
                         "libvirt:aa\tdb\t-\t1\tno\tok\n");
    EXPECT_EQ(scans, 10); // once per command that needs it
    store.config = "bad";
    EXPECT_EQ(run({"target", "scan"}), 1);
}

TEST_F(Cli, Secrets)
{
    EXPECT_EQ(run({"secret", "set", "api", "abc"}), 0);
    EXPECT_EQ(store.secrets, "[secret api]\nvalue = abc\n");
    stdin_text = " from-stdin \n";
    EXPECT_EQ(run({"secret", "set", "b.key", "-"}), 0);
    EXPECT_EQ(run({"secret", "list"}), 0);
    EXPECT_EQ(out.str(), "api\nb.key\n");
    EXPECT_NE(store.secrets.find("value = from-stdin"), std::string::npos);
    EXPECT_EQ(run({"secret", "delete", "api"}), 0);
    EXPECT_EQ(run({"secret", "delete", "api"}), 1);
    EXPECT_NE(err.str().find("api"), std::string::npos);
    EXPECT_EQ(run({"secret", "set", "a/b", "x"}), 1);
    EXPECT_EQ(run({"secret", "set", "api"}), 2);
    EXPECT_EQ(run({"secret", "delete", "api", "x"}), 2);
    EXPECT_EQ(run({"secret", "frob", "api"}), 2);
    EXPECT_EQ(run({"secret", "list", "x"}), 2);
    EXPECT_EQ(run({"secret"}), 2);
    store.fail_write = true;
    EXPECT_EQ(run({"secret", "set", "api", "x"}), 1);
    store.fail_write = false;
    store.secrets = "bad";
    EXPECT_EQ(run({"secret", "list"}), 1);
}

TEST_F(Cli, ModulesAndUnusedSections)
{
    store.config = "[priority]\nrelay = 7\nlibvirt = 3\n[libvirt]\nuri = qemu:///x\n";
    EXPECT_EQ(run({"module", "list"}), 0);
    EXPECT_EQ(out.str(), "docker-container\t1.0\t50\tloaded\nhost\t1.0\t100\tloaded\nlibvirt\t0.9\t80\tskipped\terr_x\n"
                         "relay\t1.0\t7\tloaded\n");
    EXPECT_EQ(run({"config", "check"}), 0);
    EXPECT_EQ(out.str(), "Not used, the module is not installed: [libvirt]\n"
                         "Not used, the module is not installed: [priority libvirt]\n");
    EXPECT_EQ(run({"config", "set", "priority", "hyperv", "5"}), 0);
    EXPECT_NE(store.config.find("hyperv = 5"), std::string::npos);
    EXPECT_EQ(run({"config", "set", "priority", "nobody", "5"}), 0); // checked by config check
    EXPECT_EQ(run({"config", "check"}), 1);
    EXPECT_EQ(run({"module", "frob"}), 2);
    EXPECT_EQ(run({"module", "list", "x"}), 2);
    store.config = "bad";
    EXPECT_EQ(run({"module", "list"}), 1);
}

namespace {

class ListingModule : public Module {
public:
    ListingModule(std::string name, EventLoop& loop, Expected<std::vector<Target>> targets)
        : name_(std::move(name)), loop_(loop), targets_(std::move(targets))
    {
    }
    const std::string& name() const override { return name_; }
    void configure(const ServiceConfig&) override {}
    std::optional<Claim> claims(const Mac&) override { return std::nullopt; }
    void ask(const Mac&, std::function<void(std::optional<Claim>)>) override {}
    bool supports(const Target&, Action, bool) const override { return true; }
    void perform(const Target&, const Mac&, const Request&, std::function<void(Outcome)>) override {}
    void list(std::function<void(Expected<std::vector<Target>>)> done) override
    {
        loop_.post([this, done] { done(targets_); });
    }
    void state(const Target& t, std::function<void(Expected<std::string>)> done) override
    {
        loop_.post([t, done] {
            done(t.id == "broken" ? Expected<std::string>(make_error("err_x")) : Expected<std::string>("on"));
        });
    }

private:
    std::string name_;
    EventLoop& loop_;
    Expected<std::vector<Target>> targets_;
};

} // namespace

TEST(ScanModules, LoadsAll)
{
    FakeLoop loop;
    EXPECT_TRUE(scan_modules({}, loop, nullptr).empty());
    ListingModule a("a", loop, std::vector<Target>{{"m", "M", {}}, {"broken", "B", {}}});
    ListingModule b("b", loop, make_error("err_x"));
    const auto list = scan_modules({&a, &b}, loop, nullptr);
    ASSERT_EQ(list.size(), 2U);
    EXPECT_EQ(list[0].module, "a");
    ASSERT_EQ(list[0].targets.size(), 2U);
    EXPECT_EQ(list[0].targets[0].second, "on");
    EXPECT_EQ(list[0].targets[1].second, "err_x");
    EXPECT_TRUE(list[1].error);
    EXPECT_TRUE(loop.stopped);
}

TEST(CliModuleHost, SecretsAndNoPackets)
{
    SecretMap secrets;
    secrets["api"] = Secret(std::vector<std::uint8_t>{0x61});
    auto host = make_cli_module_host(nullptr, secrets);
    EXPECT_EQ(host->secret("api"), secrets["api"]);
    EXPECT_FALSE(host->secret("none"));
    Event e{"x", Level::info, {}};
    EXPECT_FALSE(host->check(Datagram{}, Packet{}, "host", e));
    EXPECT_EQ(host->translator(), nullptr);
    host->changed();
    host->inject({"a"}, Injection{});
    host->receive(Datagram{});
}
