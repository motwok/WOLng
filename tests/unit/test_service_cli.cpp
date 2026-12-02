// SPDX-License-Identifier: AGPL-3.0-or-later
#include "service/cli.hpp"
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

    void SetUp() override { setup(ProgramKind::relay); }

    void setup(ProgramKind kind)
    {
        env = ServiceCliEnv{};
        env.kind = kind;
        env.make_store = [this](const std::string&) { return std::unique_ptr<ServiceStore>(new Proxy(store)); };
        env.is_admin = [this] { return admin; };
        env.random = [](std::span<std::uint8_t> b) {
            for (std::size_t i = 0; i < b.size(); ++i) {
                b[i] = static_cast<std::uint8_t>(i);
            }
        };
        env.host_name = [] { return std::string("my host"); };
        env.host_macs = [] { return std::set<Mac>{Mac{2, 0, 0, 0, 0, 1}}; };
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
        Status set_config(const SectionInfo& a, const std::string& b, const KeyInfo& c,
                          const std::vector<std::string>& d) override
        {
            return s_.set_config(a, b, c, d);
        }
        Expected<IniParse> read_targets() override { return s_.read_targets(); }
        Status write_targets(const TargetMap& t) override { return s_.write_targets(t); }
        Expected<IniParse> read_keys() override { return s_.read_keys(); }
        Status write_keys(const KeyMap& k) override { return s_.write_keys(k); }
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
    EXPECT_NE(out.str().find("Usage: wolng-relay"), std::string::npos);
    EXPECT_EQ(run({"-h"}), 0);
    EXPECT_EQ(run({"version"}), 0);
    EXPECT_EQ(out.str().rfind("wolng-relay ", 0), 0U);
    EXPECT_EQ(run({}), 2);
    EXPECT_EQ(run({"help", "x"}), 2);
    EXPECT_EQ(run({"bogus"}), 2);
    EXPECT_NE(err.str().find("wolng-relay help"), std::string::npos);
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

TEST_F(Cli, HostdTargetsAndCustomResolver)
{
    setup(ProgramKind::hostd);
    store.keys = "[key 1]\nsecret = MFRGGZDFMZTWQ2LK\n";
    EXPECT_EQ(run({"target", "grant", "aa-bb-cc-dd-ee-ff", "1"}), 1);
    EXPECT_EQ(run({"target", "grant", "host", "1"}), 0);

    env.resolve_target = [](const std::string& in) -> Expected<TargetInfo> {
        return TargetInfo{"docker:" + in, in, {}, true};
    };
    env.describe_target = [](const std::string& id) { return TargetInfo{id, "web", {}, true}; };
    EXPECT_EQ(run({"target", "grant", "web", "1"}), 0);
    EXPECT_EQ(run({"target", "list"}), 0);
    EXPECT_NE(out.str().find("docker:web\tweb\t-\t1\tno\tok"), std::string::npos);
    EXPECT_EQ(run({"target", "remove", "web"}), 0);
}

TEST(CliHelpers, OtpauthUri)
{
    EXPECT_EQ(otpauth_uri("a.b_c", 3, "X"),
              "otpauth://totp/WOLng:a.b_c-3?secret=X&issuer=WOLng&algorithm=SHA1&digits=6&period=30");
}
