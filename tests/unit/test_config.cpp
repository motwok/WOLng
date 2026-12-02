// SPDX-License-Identifier: AGPL-3.0-or-later
#include "core/config.hpp"

#include <gtest/gtest.h>

using namespace wolng;

namespace {

ConfigLoad load(const std::string& text, ProgramKind kind = ProgramKind::relay)
{
    const auto parsed = parse_ini(text, "c");
    EXPECT_TRUE(parsed.errors.empty());
    return load_config(parsed.document, kind);
}

std::vector<std::string> ids(const ConfigLoad& r)
{
    std::vector<std::string> out;
    for (const auto& e : r.errors) {
        out.push_back(e.id);
    }
    return out;
}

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

    const auto text = format_config(c, ProgramKind::relay);
    const auto again = load(text);
    ASSERT_TRUE(again.errors.empty());
    EXPECT_EQ(format_config(again.config, ProgramKind::relay), text);
    EXPECT_TRUE(changed_sections(c, again.config, ProgramKind::relay).empty());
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

TEST(Config, SchemaPerProgram)
{
    EXPECT_EQ(ids(load("[relay]\n", ProgramKind::hostd)), (std::vector<std::string>{"err_cfg_unknown_section"}));
    EXPECT_EQ(ids(load("[host]\nenabled = no\n", ProgramKind::hostd)),
              (std::vector<std::string>{"err_cfg_unknown_key"}));
    EXPECT_EQ(ids(load("[mac 02:00:00:00:00:01]\nforward = 1.2.3.4:9\n", ProgramKind::hostd)),
              (std::vector<std::string>{"err_cfg_unknown_key"}));
    EXPECT_TRUE(load("[host]\nenabled = no\n", ProgramKind::vmd).errors.empty());

    const auto hostd = format_config(default_config(), ProgramKind::hostd);
    EXPECT_EQ(hostd.find("enabled"), std::string::npos);
    EXPECT_EQ(hostd.find("[relay]"), std::string::npos);
    EXPECT_NE(format_config(default_config(), ProgramKind::hyperv).find("enabled = yes"), std::string::npos);
}

TEST(Config, Names)
{
    EXPECT_EQ(program_name(ProgramKind::hyperv), "wolng-hyperv");
    EXPECT_EQ(program_name(ProgramKind::vmd), "wolng-vmd");
    EXPECT_EQ(program_name(ProgramKind::relay), "wolng-relay");
    EXPECT_EQ(program_name(ProgramKind::hostd), "wolng-hostd");
    EXPECT_EQ(service_key_name(ProgramKind::hyperv), "HyperV");
    EXPECT_EQ(service_key_name(ProgramKind::vmd), "VM");
    EXPECT_EQ(service_key_name(ProgramKind::relay), "Relay");
    EXPECT_EQ(service_key_name(ProgramKind::hostd), "Host");
}

TEST(Config, Lookup)
{
    const auto* general = find_section(ProgramKind::relay, "general");
    ASSERT_NE(general, nullptr);
    EXPECT_EQ(general->registry_name, "General");
    EXPECT_NE(find_key(*general, "listen"), nullptr);
    EXPECT_EQ(find_key(*general, "nope"), nullptr);
    EXPECT_EQ(find_section(ProgramKind::relay, "nope"), nullptr);
    EXPECT_EQ(canonical_arg(ArgKind::mac, "aabbccddeeff"), "AA:BB:CC:DD:EE:FF");
    EXPECT_FALSE(canonical_arg(ArgKind::mac, "x"));
    EXPECT_EQ(canonical_arg(ArgKind::name, "libvirt"), "libvirt");
    EXPECT_FALSE(canonical_arg(ArgKind::name, ""));
}

TEST(Config, ChangedSections)
{
    auto a = default_config();
    auto b = a;
    b.totp_window = 2;
    MacSettings m;
    m.mac = *parse_mac("02:00:00:00:00:01");
    b.macs.push_back(m);
    EXPECT_EQ(changed_sections(a, b, ProgramKind::hostd),
              (std::vector<std::string>{"general", "mac 02:00:00:00:00:01"}));
    EXPECT_EQ(changed_sections(b, a, ProgramKind::hostd),
              (std::vector<std::string>{"general", "mac 02:00:00:00:00:01"}));
}
