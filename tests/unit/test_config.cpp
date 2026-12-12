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

#include "core/config.hpp"

#include <gtest/gtest.h>

using namespace wolng;

namespace {

ConfigLoad load(const std::string& text, const ModuleNames& loaded = all_modules())
{
    const auto parsed = parse_ini(text, "c");
    EXPECT_TRUE(parsed.errors.empty());
    return load_config(parsed.document, loaded);
}

std::vector<std::string> ids(const ConfigLoad& r)
{
    std::vector<std::string> out;
    for (const auto& e : r.errors) {
        out.push_back(e.id);
    }
    return out;
}

#if defined(_WIN32)
const std::string run_as_line;
#else
const std::string run_as_line = "run_as = alice\n";
#endif

} // namespace

TEST(Config, Defaults)
{
    const auto r = load("");
    ASSERT_TRUE(r.errors.empty());
    const auto& c = r.config;
    ASSERT_EQ(c.listen.size(), 1U);
    EXPECT_EQ(c.listen[0].port, 9);
    EXPECT_TRUE(c.rebind);
    EXPECT_EQ(c.totp_window, 1U);
    EXPECT_EQ(c.max_failures_per_minute, 10U);
    EXPECT_EQ(c.max_failures_total_per_minute, 30U);
    EXPECT_EQ(c.log_level, Level::info);
    EXPECT_TRUE(c.host_enabled);
    EXPECT_TRUE(c.host_macs.empty());
    EXPECT_EQ(c.host_shutdown_delay, 60U);
    EXPECT_EQ(c.host_restart_delay, 60U);
    EXPECT_TRUE(c.forward_unknown);
    EXPECT_FALSE(c.strip_password);
    EXPECT_EQ(c.protect_mode, ProtectMode::off);
    EXPECT_EQ(c.forward_rate, 10U);
    EXPECT_EQ(c.forward_burst, 20U);
    EXPECT_EQ(c.dedup_window, 2U);
}

TEST(Config, AllKeys)
{
    const auto r = load("[general]\nlisten = 9\nlisten = 4000 @ eth0\nrebind = no\ntotp_window = 3\n"
                        "max_failures_per_minute = 5\nmax_failures_total_per_minute = 50\nlog_level = debug\n"
                        "[host]\nenabled = no\nmac = 02:00:00:00:00:01\nshutdown_delay = 0\nrestart_delay = 86400\n"
                        "[relay]\nforward = 192.168.2.255:9\nforward_unknown = no\nstrip_password = yes\n"
                        "protect_mode = exclude\nprotect = 02-00-00-00-00-02\nforward_rate = 3\nforward_burst = 4\n"
                        "dedup_window = 0\n"
                        "[mac 0200.0000.0003]\nshutdown_delay = 7\nrestart_delay = 8\nforward = [::1]:9\n"
                        "strip_password = no\n"
                        "[mac 02:00:00:00:00:04]\n");
    ASSERT_TRUE(r.errors.empty()) << r.errors[0].id;
    const auto& c = r.config;
    EXPECT_EQ(c.listen.size(), 2U);
    EXPECT_FALSE(c.rebind);
    EXPECT_EQ(c.totp_window, 3U);
    EXPECT_EQ(c.max_failures_per_minute, 5U);
    EXPECT_EQ(c.max_failures_total_per_minute, 50U);
    EXPECT_EQ(c.log_level, Level::debug);
    EXPECT_FALSE(c.host_enabled);
    EXPECT_EQ(c.host_macs.size(), 1U);
    EXPECT_EQ(c.host_shutdown_delay, 0U);
    EXPECT_EQ(c.host_restart_delay, 86400U);
    EXPECT_EQ(c.forward.size(), 1U);
    EXPECT_FALSE(c.forward_unknown);
    EXPECT_TRUE(c.strip_password);
    EXPECT_EQ(c.protect_mode, ProtectMode::exclude);
    EXPECT_EQ(c.protect.size(), 1U);
    EXPECT_EQ(c.forward_rate, 3U);
    EXPECT_EQ(c.forward_burst, 4U);
    EXPECT_EQ(c.dedup_window, 0U);
    ASSERT_EQ(c.macs.size(), 2U);
    const auto* m = c.find_mac(*parse_mac("02:00:00:00:00:03"));
    ASSERT_NE(m, nullptr);
    EXPECT_EQ(m->shutdown_delay, 7U);
    EXPECT_EQ(m->restart_delay, 8U);
    ASSERT_TRUE(m->forward);
    EXPECT_EQ(m->forward->size(), 1U);
    EXPECT_EQ(m->strip_password, false);
    EXPECT_EQ(c.find_mac(*parse_mac("02:00:00:00:00:09")), nullptr);

    const auto text = format_config(c, all_modules());
    const auto again = load(text);
    ASSERT_TRUE(again.errors.empty());
    EXPECT_EQ(format_config(again.config, all_modules()), text);
    EXPECT_TRUE(changed_sections(c, again.config, all_modules()).empty());
}

TEST(Config, Errors)
{
    const auto r = load("[general]\nlisten = x\ntotp_window = 11\nrebind = maybe\nlog_level = loud\n"
                        "rebind = yes\nrebind = no\nfoo = 1\n"
                        "[relay]\nprotect_mode = all\nprotect = zz\nforward = nowhere\nforward_rate = 0\n"
                        "[mac zz]\n[mac 02:00:00:00:00:01]\n[mac 02-00-00-00-00-01]\n[general x]\n[unknown]\n"
                        "[host]\nmac = 02:00:00:00:00:05\nmac = 02:00:00:00:00:05\n");
    EXPECT_EQ(ids(r), (std::vector<std::string>{"err_cfg_bad_value", "err_cfg_out_of_range", "err_cfg_bad_value",
                                                "err_cfg_bad_value", "err_cfg_duplicate_key", "err_cfg_duplicate_key",
                                                "err_cfg_unknown_key", "err_cfg_bad_value", "err_cfg_bad_value",
                                                "err_cfg_bad_value", "err_cfg_out_of_range", "err_cfg_bad_arg",
                                                "err_cfg_duplicate_section", "err_cfg_unexpected_arg",
                                                "err_cfg_unknown_section", "err_cfg_duplicate_host_mac"}));
    EXPECT_EQ(r.errors[1].args, (std::vector<std::string>{"c:3", "totp_window", "11", "0", "10"}));
}

TEST(Config, ProtectIncludeNeedsList)
{
    EXPECT_EQ(ids(load("[relay]\nprotect_mode = include\n")), (std::vector<std::string>{"err_cfg_protect_empty"}));
    EXPECT_TRUE(load("[relay]\nprotect_mode = include\nprotect = 02:00:00:00:00:01\n").errors.empty());
    EXPECT_TRUE(load("[relay]\nprotect_mode = off\n").errors.empty());
}

TEST(Config, ModulesNotLoaded)
{
    const ModuleNames host_only{"host"};
    const auto r =
        load("[relay]\nforward = 1.2.3.4:9\n[mac 02:00:00:00:00:01]\nforward = 1.2.3.4:9\nshutdown_delay = 3\n"
             "[profile x]\nlist = l\n[docker]\nsocket = /s\n[priority]\nrelay = 4\nhost = 7\n",
             host_only);
    ASSERT_TRUE(r.errors.empty()) << ids(r).front();
    EXPECT_EQ(r.unused, (std::vector<std::string>{"relay", "mac 02:00:00:00:00:01 forward", "profile x", "docker",
                                                  "priority relay"}));
    EXPECT_EQ(r.config.priority, (std::map<std::string, std::uint32_t>{{"host", 7}}));
    EXPECT_EQ(r.config.find_mac(*parse_mac("02:00:00:00:00:01"))->shutdown_delay, 3U);

    const auto text = format_config(default_config(), host_only);
    EXPECT_NE(text.find("[priority]\nhost = 100\n"), std::string::npos) << text;
    EXPECT_EQ(text.find("[relay]"), std::string::npos);
    EXPECT_EQ(text.find("[docker]"), std::string::npos);
    EXPECT_EQ(text.find("[hyperv]"), std::string::npos);
    EXPECT_EQ(text.find("[libvirt]"), std::string::npos);
    EXPECT_EQ(text.find("[compose]"), std::string::npos);

    // docker-compose alone: [docker] without enabled, [compose] enabled.
    const auto compose = load("[docker]\nenabled = no\n[compose]\nenabled = no\n", ModuleNames{"docker-compose"});
    EXPECT_EQ(compose.unused, (std::vector<std::string>{"docker enabled"}));
    EXPECT_EQ(compose.config.compose_enabled, std::optional<bool>(false));
    const auto ctext = format_config(compose.config, ModuleNames{"docker-compose"});
    EXPECT_NE(ctext.find("[docker]\nsocket = "), std::string::npos) << ctext;
    EXPECT_NE(ctext.find("[compose]\nenabled = no\ncommand = docker compose\n"), std::string::npos) << ctext;
    const auto stacks = load("[compose]\nstacks = /srv/a\nstacks = /srv/b/*\ncommand = docker-compose -f x\n",
                             ModuleNames{"docker-compose"});
    EXPECT_TRUE(stacks.errors.empty());
    EXPECT_EQ(stacks.config.compose_stacks, (std::vector<std::string>{"/srv/a", "/srv/b/*"}));
    EXPECT_EQ(stacks.config.compose_command, "docker-compose -f x");
    EXPECT_NE(format_config(stacks.config, ModuleNames{"docker-compose"})
                  .find("stacks = /srv/a\nstacks = /srv/b/*\ncommand = docker-compose -f x\n"),
              std::string::npos);
    EXPECT_FALSE(load("[compose]\ncommand = \"unclosed\n", ModuleNames{"docker-compose"}).errors.empty());

    const ModuleNames portainer{"docker-portainer"};
    const auto p = load("[portainer]\nenabled = yes\nurl = HTTPS://p:9443\napi_key = pk\nverify_tls = no\ntimeout = 9\n"
                        "update_timeout = 99\n",
                        portainer);
    ASSERT_TRUE(p.errors.empty()) << ids(p).front();
    EXPECT_EQ(p.config.portainer_enabled, std::optional<bool>(true));
    EXPECT_EQ(p.config.portainer_url, "HTTPS://p:9443");
    EXPECT_EQ(p.config.portainer_api_key, "pk");
    EXPECT_FALSE(p.config.portainer_verify_tls);
    EXPECT_EQ(p.config.portainer_timeout, 9U);
    EXPECT_EQ(p.config.portainer_update_timeout, 99U);
    EXPECT_NE(format_config(p.config, portainer)
                  .find("[portainer]\nenabled = yes\nurl = HTTPS://p:9443\napi_key = pk\nverify_tls = no\ntimeout = 9\n"
                        "update_timeout = 99\n"),
              std::string::npos);
    EXPECT_EQ(format_config(default_config(), portainer).find("url ="), std::string::npos);
    EXPECT_EQ(ids(load("[portainer]\nurl = http://p\napi_key = a/b\n", portainer)),
              (std::vector<std::string>{"err_cfg_portainer_url", "err_secret_name"}));
}

TEST(Config, Priorities)
{
    ServiceConfig c = default_config();
    Profile p;
    p.name = "vbox";
    p.list = "l";
    c.profiles.push_back(p);
    for (const auto& [name, priority] : std::vector<std::pair<std::string, std::uint32_t>>{{"host", 100},
                                                                                           {"hyperv", 80},
                                                                                           {"libvirt", 80},
                                                                                           {"multiplex", 90},
                                                                                           {"docker-compose", 60},
                                                                                           {"docker-container", 50},
                                                                                           {"command", 40},
                                                                                           {"relay", 0}}) {
        EXPECT_EQ(default_priority(name), priority) << name;
        EXPECT_EQ(c.priority_of(name), priority) << name;
    }
    EXPECT_EQ(c.profile_priority("vbox"), 40U);
    c.priority["command"] = 30;
    EXPECT_EQ(c.profile_priority("vbox"), 30U);
    c.priority["vbox"] = 90;
    EXPECT_EQ(c.profile_priority("vbox"), 90U);

    const auto r = load("[profile vbox]\nlist = l\n[priority]\nvbox = 5\nrelay = 1000\n");
    ASSERT_TRUE(r.errors.empty());
    EXPECT_EQ(r.config.profile_priority("vbox"), 5U);
    const auto text = format_config(r.config, all_modules());
    EXPECT_NE(text.find("[priority]\nhost = 100\ncommand = 40\nrelay = 1000\nhyperv = 80\nlibvirt = 80\n"
                        "docker-container = 50\ndocker-compose = 60\ndocker-portainer = 55\nmultiplex = 90\n"
                        "vbox = 5\n"),
              std::string::npos)
        << text;
    EXPECT_EQ(ids(load("[priority]\nnobody = 1\nrelay = 1001\n")),
              (std::vector<std::string>{"err_cfg_out_of_range", "err_cfg_priority_unknown"}));
    EXPECT_EQ(all_modules().size(), release_modules().size());
}

TEST(Config, Lookup)
{
    const auto* general = find_section("general");
    ASSERT_NE(general, nullptr);
    EXPECT_EQ(general->registry_name, "General");
    EXPECT_NE(find_key(*general, "listen"), nullptr);
    EXPECT_EQ(find_key(*general, "nope"), nullptr);
    EXPECT_EQ(find_section("nope"), nullptr);
    EXPECT_EQ(canonical_arg(ArgKind::mac, "aabbccddeeff"), "AA:BB:CC:DD:EE:FF");
    EXPECT_FALSE(canonical_arg(ArgKind::mac, "x"));
    EXPECT_EQ(canonical_arg(ArgKind::name, "vbox"), "vbox");
    EXPECT_FALSE(canonical_arg(ArgKind::name, "libvirt"));
    EXPECT_FALSE(canonical_arg(ArgKind::name, ""));
    const auto* priority = find_section("priority");
    EXPECT_EQ(find_key(*priority, "anything"), &priority->keys.front());
    EXPECT_EQ(find_key(*priority, ""), nullptr);
    const auto* mac = find_section("mac");
    EXPECT_TRUE(is_loaded(*mac, ModuleNames{}));
    EXPECT_FALSE(is_loaded(*mac, *find_key(*mac, "forward"), ModuleNames{}));
    EXPECT_TRUE(is_loaded(*mac, *find_key(*mac, "forward"), ModuleNames{"relay"}));
    EXPECT_TRUE(is_loaded(*mac, *find_key(*mac, "shutdown_delay"), ModuleNames{}));
    EXPECT_FALSE(is_loaded(*find_section("docker"), ModuleNames{"host"}));
}

TEST(Config, ChangedSections)
{
    auto a = default_config();
    auto b = a;
    b.totp_window = 2;
    MacSettings m;
    m.mac = *parse_mac("02:00:00:00:00:01");
    b.macs.push_back(m);
    EXPECT_EQ(changed_sections(a, b, all_modules()), (std::vector<std::string>{"general", "mac 02:00:00:00:00:01"}));
    EXPECT_EQ(changed_sections(b, a, all_modules()), (std::vector<std::string>{"general", "mac 02:00:00:00:00:01"}));
}

TEST(Config, MachineSections)
{
    const auto r = load(std::string("[machines]\ncache_ttl = 5\nshutdown_delay = 1\nrestart_delay = 2\n"
                                    "[libvirt]\nenabled = yes\nuri = test:///default\ntimeout = 7\n"
                                    "[docker]\nenabled = no\nsocket = /run/d.sock\ntimeout = 9\n"
                                    "[profile vbox]\nlist = /opt/list \"a b\"\nstatus = st {id}\nstart = go {id}\n"
                                    "shutdown = a\nshutdown_now = b\nstop = c\nreset = d\nrestart = e\n"
                                    "running_states = on\nrunning_states = busy\ntimeout = 3\n") +
                        run_as_line);
    ASSERT_TRUE(r.errors.empty()) << ids(r).front();
    const auto& c = r.config;
    EXPECT_EQ(c.cache_ttl, 5U);
    EXPECT_EQ(c.machine_shutdown_delay, 1U);
    EXPECT_EQ(c.machine_restart_delay, 2U);
    EXPECT_EQ(c.libvirt_enabled, std::optional<bool>(true));
    EXPECT_EQ(c.libvirt_uri, "test:///default");
    EXPECT_EQ(c.libvirt_timeout, 7U);
    EXPECT_EQ(c.docker_enabled, std::optional<bool>(false));
    EXPECT_EQ(c.docker_socket, "/run/d.sock");
    EXPECT_EQ(c.docker_timeout, 9U);
    ASSERT_EQ(c.profiles.size(), 1U);
    const auto& p = c.profiles[0];
    EXPECT_EQ(p.name, "vbox");
    EXPECT_EQ(p.list, "/opt/list \"a b\"");
    EXPECT_EQ(p.command(Action::start), "go {id}");
    EXPECT_EQ(p.command(Action::shutdown), "a");
    EXPECT_EQ(p.command(Action::shutdown_now), "b");
    EXPECT_EQ(p.command(Action::stop), "c");
    EXPECT_EQ(p.command(Action::reset), "d");
    EXPECT_EQ(p.command(Action::update), "");
    EXPECT_EQ(p.command(Action::restart), "e");
    EXPECT_EQ(p.running_states, (std::vector<std::string>{"on", "busy"}));
    EXPECT_EQ(p.timeout, 3U);
    EXPECT_EQ(p.run_as, run_as_line.empty() ? "" : "alice");

    const auto text = format_config(c, all_modules());
    EXPECT_NE(text.find("[libvirt]\nenabled = yes\nuri = test:///default\ntimeout = 7\n"), std::string::npos) << text;
    EXPECT_NE(text.find("[docker]\nenabled = no\nsocket = /run/d.sock\ntimeout = 9\n"), std::string::npos);
    EXPECT_NE(text.find("[profile vbox]\nlist = /opt/list \"a b\"\nstatus = st {id}\n"), std::string::npos);
    EXPECT_NE(text.find("running_states = busy\ntimeout = 3\n" + run_as_line), std::string::npos);
    EXPECT_EQ(load(text).config.profiles, c.profiles);

    const auto hyperv = load("[hyperv]\nenabled = no\ntimeout = 30\n[profile x]\nlist = l\n");
    ASSERT_TRUE(hyperv.errors.empty());
    EXPECT_EQ(hyperv.config.hyperv_enabled, std::optional<bool>(false));
    EXPECT_EQ(hyperv.config.hyperv_timeout, 30U);
    EXPECT_NE(format_config(hyperv.config, all_modules()).find("[hyperv]\nenabled = no\ntimeout = 30\n"),
              std::string::npos);
    EXPECT_NE(format_config(default_config(), all_modules()).find("socket = " + default_docker_socket()),
              std::string::npos);
    EXPECT_FALSE(default_config().hyperv_enabled.has_value());
}

TEST(Config, MachineErrors)
{
    EXPECT_EQ(ids(load("[profile x]\nstart = a\n")), (std::vector<std::string>{"err_cfg_profile_incomplete"}));
    EXPECT_EQ(ids(load("[profile docker]\nlist = a\n")), (std::vector<std::string>{"err_cfg_bad_arg"}));
    EXPECT_EQ(ids(load("[profile a/b]\nlist = a\n")), (std::vector<std::string>{"err_cfg_bad_arg"}));
    EXPECT_EQ(ids(load("[profile x]\nlist = \"open\n")),
              (std::vector<std::string>{"err_cfg_bad_value", "err_cfg_profile_incomplete"}));
#if defined(_WIN32)
    EXPECT_EQ(ids(load("[profile x]\nlist = a\nrun_as = b\n")), (std::vector<std::string>{"err_cfg_unknown_key"}));
#endif
    for (const auto* name : {"command", "relay", "docker-compose", "portainer", "compose"}) {
        EXPECT_EQ(ids(load(std::string("[profile ") + name + "]\nlist = a\n")),
                  (std::vector<std::string>{"err_cfg_bad_arg"}))
            << name;
    }
    EXPECT_EQ(ids(load("[libvirt]\nuri =\n")), (std::vector<std::string>{"err_cfg_bad_value"}));
    EXPECT_TRUE(is_cross_key_rule("err_cfg_protect_empty"));
    EXPECT_TRUE(is_cross_key_rule("err_cfg_profile_incomplete"));
    EXPECT_FALSE(is_cross_key_rule("err_cfg_bad_value"));
}

TEST(Config, Multiplex)
{
    const auto r = load("[multiplex web]\nmac = 02:00:00:00:20:01\ntargets = libvirt:db01\ntargets = compose:app\n"
                        "[multiplex all]\nmac = 02-00-00-00-20-02\ntargets = web\ntargets = host\n"
                        "[profile web]\nlist = l\n");
    ASSERT_TRUE(r.errors.empty());
    ASSERT_EQ(r.config.multiplex.size(), 2U);
    const auto& web = r.config.multiplex[0];
    EXPECT_EQ(web.id(), "multiplex:web");
    EXPECT_EQ(web.mac, (Mac{0x02, 0, 0, 0, 0x20, 0x01}));
    EXPECT_EQ(web.targets, (std::vector<std::string>{"libvirt:db01", "compose:app"}));
    EXPECT_EQ(find_group(r.config.multiplex, "WEB"), &web);
    EXPECT_EQ(find_group(r.config.multiplex, "multiplex:all"), &r.config.multiplex[1]);
    EXPECT_EQ(find_group(r.config.multiplex, "02:00:00:00:20:02"), &r.config.multiplex[1]);
    EXPECT_EQ(find_group(r.config.multiplex, "02:00:00:00:20:03"), nullptr);
    EXPECT_EQ(find_group(r.config.multiplex, "host"), nullptr);

    const auto text = format_config(r.config, all_modules());
    EXPECT_NE(text.find("[multiplex web]\nmac = 02:00:00:00:20:01\ntargets = libvirt:db01\ntargets = compose:app\n"),
              std::string::npos)
        << text;
    EXPECT_EQ(format_config(r.config, ModuleNames{"host"}).find("multiplex"), std::string::npos);
    EXPECT_EQ(load(text).config.multiplex, r.config.multiplex);
    EXPECT_EQ(load("[multiplex web]\nmac = 02:00:00:00:20:01\n", ModuleNames{"host"}).unused,
              (std::vector<std::string>{"multiplex web"}));

    EXPECT_EQ(ids(load("[multiplex a]\nmac = 02:00:00:00:20:01\n[multiplex b]\ntargets = x\n")),
              (std::vector<std::string>{"err_cfg_multiplex_incomplete", "err_cfg_multiplex_incomplete"}));
    EXPECT_TRUE(is_cross_key_rule("err_cfg_multiplex_incomplete"));
    EXPECT_EQ(ids(load("[multiplex a]\nmac = 02:00:00:00:20:01\ntargets = x\n"
                       "[multiplex b]\nmac = 02:00:00:00:20:01\ntargets = y\n")),
              (std::vector<std::string>{"err_cfg_multiplex_mac"}));
    EXPECT_EQ(ids(load("[multiplex host]\nmac = 02:00:00:00:20:01\ntargets = x\n")),
              (std::vector<std::string>{"err_cfg_bad_arg"}));
    EXPECT_EQ(ids(load("[multiplex a]\nmac = 02:00:00:00:20:01\ntargets = x\n"
                       "[multiplex a]\nmac = 02:00:00:00:20:02\ntargets = y\n")),
              (std::vector<std::string>{"err_cfg_duplicate_section"}));

    // Cycles, also through a MAC and a group id; a group reached twice without a cycle is fine.
    const auto cycle = load("[multiplex a]\nmac = 02:00:00:00:20:01\ntargets = b\ntargets = c\n"
                            "[multiplex b]\nmac = 02:00:00:00:20:02\ntargets = c\n"
                            "[multiplex c]\nmac = 02:00:00:00:20:03\ntargets = x\n"
                            "[multiplex d]\nmac = 02:00:00:00:20:04\ntargets = multiplex:e\n"
                            "[multiplex e]\nmac = 02:00:00:00:20:05\ntargets = 02:00:00:00:20:04\n");
    ASSERT_EQ(ids(cycle), (std::vector<std::string>{"err_cfg_multiplex_cycle"}));
    EXPECT_EQ(cycle.errors[0].args, (std::vector<std::string>{"d -> e -> d"}));
    const auto self = load("[multiplex a]\nmac = 02:00:00:00:20:01\ntargets = a\n");
    ASSERT_EQ(ids(self), (std::vector<std::string>{"err_cfg_multiplex_cycle"}));
    EXPECT_EQ(self.errors[0].args, (std::vector<std::string>{"a -> a"}));
}
