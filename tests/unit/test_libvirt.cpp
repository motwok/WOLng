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

#if defined(__linux__)

#include "modules/libvirt/libvirt_backend.hpp"
#include "unit/fakes.hpp"

#include <gtest/gtest.h>

#include <cstdlib>
#include <cstring>

using namespace wolng;
using namespace wolng::test;

namespace {

struct FakeDomain {
    std::string uuid;
    std::string name;
    std::string xml;
    int state = VIR_DOMAIN_SHUTOFF;
    bool uuid_fails = false;
    bool no_name = false;
    bool no_xml = false;
};

struct FakeVirt {
    int opens = 0;
    int closes = 0;
    int refs = 0;
    int frees = 0;
    bool open_fails = false;
    bool version_fails = false;
    unsigned long version = 8000000;
    int alive = 1;
    bool list_fails = false;
    bool lookup_fails = false;
    bool state_fails = false;
    int result = 0;
    bool no_message = false;
    std::vector<FakeDomain> domains;
    std::vector<std::string> calls;
    virError error{};
};

FakeVirt fake;

virDomainPtr domain_ptr(std::size_t i)
{
    return reinterpret_cast<virDomainPtr>(static_cast<std::uintptr_t>(i + 1));
}

FakeDomain& dom(virDomainPtr p)
{
    return fake.domains[reinterpret_cast<std::uintptr_t>(p) - 1];
}

int act(const char* name)
{
    fake.calls.emplace_back(name);
    return fake.result;
}

LibvirtApi fake_api()
{
    LibvirtApi a;
    a.connect_open = [](const char*) -> virConnectPtr {
        ++fake.opens;
        return fake.open_fails ? nullptr : reinterpret_cast<virConnectPtr>(&fake);
    };
    a.connect_close = [](virConnectPtr) {
        ++fake.closes;
        return 0;
    };
    a.connect_ref = [](virConnectPtr) {
        ++fake.refs;
        return 0;
    };
    a.get_lib_version = [](virConnectPtr, unsigned long* v) {
        *v = fake.version;
        return fake.version_fails ? -1 : 0;
    };
    a.is_alive = [](virConnectPtr) { return fake.alive; };
    a.list_all_domains = [](virConnectPtr, virDomainPtr** out, unsigned int) {
        if (fake.list_fails) {
            return -1;
        }
        *out = static_cast<virDomainPtr*>(std::malloc(sizeof(virDomainPtr) * (fake.domains.size() + 1)));
        for (std::size_t i = 0; i < fake.domains.size(); ++i) {
            (*out)[i] = domain_ptr(i);
        }
        return static_cast<int>(fake.domains.size());
    };
    a.lookup_by_uuid = [](virConnectPtr, const char* uuid) -> virDomainPtr {
        for (std::size_t i = 0; i < fake.domains.size(); ++i) {
            if (!fake.lookup_fails && fake.domains[i].uuid == uuid) {
                return domain_ptr(i);
            }
        }
        return nullptr;
    };
    a.domain_free = [](virDomainPtr) {
        ++fake.frees;
        return 0;
    };
    a.get_uuid = [](virDomainPtr d, char* buf) {
        std::strcpy(buf, dom(d).uuid.c_str());
        return dom(d).uuid_fails ? -1 : 0;
    };
    a.get_name = [](virDomainPtr d) { return dom(d).no_name ? nullptr : dom(d).name.c_str(); };
    a.get_xml = [](virDomainPtr d, unsigned int) { return dom(d).no_xml ? nullptr : strdup(dom(d).xml.c_str()); };
    a.get_state = [](virDomainPtr d, int* state, int* reason, unsigned int) {
        *state = dom(d).state;
        *reason = 0;
        return fake.state_fails ? -1 : 0;
    };
    a.create = [](virDomainPtr) { return act("create"); };
    a.shutdown = [](virDomainPtr) { return act("shutdown"); };
    a.destroy = [](virDomainPtr) { return act("destroy"); };
    a.reset = [](virDomainPtr, unsigned int) { return act("reset"); };
    a.reboot = [](virDomainPtr, unsigned int) { return act("reboot"); };
    a.last_error = []() -> virErrorPtr {
        fake.error.message = const_cast<char*>("fake failure");
        return fake.no_message ? nullptr : &fake.error;
    };
    return a;
}

struct Libvirt : ::testing::Test {
    DlApi saved = dl_api();
    int loads = 0;
    void SetUp() override { fake = FakeVirt{}; }
    void TearDown() override { dl_api() = saved; }

    std::unique_ptr<LibvirtBackend> backend()
    {
        return std::make_unique<LibvirtBackend>(
            [this]() -> Expected<LibvirtApi> {
                ++loads;
                return fake_api();
            },
            "qemu:///system");
    }
};

const Mac mac1{0x52, 0x54, 0, 0, 0, 0x01};

} // namespace

TEST(LibvirtXml, Macs)
{
    const auto xml = R"(<domain><devices>
        <interface type='network'><mac address='52:54:00:00:00:01'/><source network='default'/></interface>
        <interface type="bridge">
          <mac  address="52:54:00:00:00:02" />
        </interface>
        <interface type='user'><model type='virtio'/></interface>
        <interface type='direct'><mac xaddress='52:54:00:00:00:09' address=52:54/></interface>
        <interface type='x'><mac address='52:54:00:00:00:01'/></interface>
        <interface type='y'><mac address='zz'/></interface>
        <hostdev><mac address='52:54:00:00:00:08'/></hostdev>
        <interface type='z'><mac address='52:54:00:00:00:03)";
    EXPECT_EQ(domain_xml_macs(xml), (std::vector<Mac>{mac1, Mac{0x52, 0x54, 0, 0, 0, 0x02}}));
    EXPECT_EQ(domain_xml_macs("<interface><mac address='52:54:00:00:00:04'").size(), 1U);
    EXPECT_TRUE(domain_xml_macs("").empty());
}

TEST(LibvirtXml, States)
{
    EXPECT_EQ(libvirt_state_name(VIR_DOMAIN_NOSTATE), "nostate");
    EXPECT_EQ(libvirt_state_name(VIR_DOMAIN_RUNNING), "running");
    EXPECT_EQ(libvirt_state_name(VIR_DOMAIN_BLOCKED), "blocked");
    EXPECT_EQ(libvirt_state_name(VIR_DOMAIN_PAUSED), "paused");
    EXPECT_EQ(libvirt_state_name(VIR_DOMAIN_SHUTDOWN), "in shutdown");
    EXPECT_EQ(libvirt_state_name(VIR_DOMAIN_SHUTOFF), "shutoff");
    EXPECT_EQ(libvirt_state_name(VIR_DOMAIN_CRASHED), "crashed");
    EXPECT_EQ(libvirt_state_name(VIR_DOMAIN_PMSUSPENDED), "pmsuspended");
}

TEST_F(Libvirt, ConnectAndList)
{
    {
        LibvirtBackend failing([]() -> Expected<LibvirtApi> { return make_error("err_libvirt_missing", {"x"}); }, "u");
        EXPECT_EQ(failing.list().error().id, "err_libvirt_missing");
    }
    auto b = backend();
    fake.open_fails = true;
    EXPECT_EQ(b->list().error().args, (std::vector<std::string>{"virConnectOpen", "fake failure"}));
    fake.open_fails = false;
    fake.version = 7009000;
    EXPECT_EQ(b->list().error().args, (std::vector<std::string>{"7.9.0", "8.0.0"}));
    fake.version = 8000000;
    fake.version_fails = true;
    EXPECT_EQ(b->list().error().id, "err_libvirt_version");
    fake.version_fails = false;
    EXPECT_EQ(fake.closes, 2);

    fake.domains = {{"u1", "one", "<interface><mac address='52:54:00:00:00:01'/></interface>"},
                    {"u2", "", "", 0, true},
                    {"u3", "three", "", 0, false, true, true}};
    const auto list = b->list();
    ASSERT_TRUE(list);
    ASSERT_EQ(list->size(), 2U);
    EXPECT_EQ((*list)[0], (Machine{"u1", "one", {mac1}}));
    EXPECT_EQ((*list)[1], (Machine{"u3", "u3", {}}));
    EXPECT_EQ(fake.frees, 3);
    EXPECT_EQ(loads, 1);

    // A failed call on a dead connection: the next call opens a new one.
    fake.list_fails = true;
    fake.alive = 0;
    fake.no_message = true;
    EXPECT_EQ(b->list().error().args, (std::vector<std::string>{"virConnectListAllDomains", "-"}));
    fake.alive = 1;
    const int opens = fake.opens;
    EXPECT_FALSE(b->list());
    EXPECT_EQ(fake.opens, opens + 1);
    const int closes = fake.closes;
    b.reset();
    EXPECT_EQ(fake.closes, closes + 1);
}

TEST_F(Libvirt, Actions)
{
    auto b = backend();
    fake.domains = {{"u1", "one", "", VIR_DOMAIN_SHUTOFF}};
    const Machine vm{"u1", "one", {}};
    const auto run = [&](Action a, int state) {
        fake.domains[0].state = state;
        fake.calls.clear();
        auto o = b->perform(vm, a);
        return std::make_pair(o, fake.calls.empty() ? std::string() : fake.calls[0]);
    };
    EXPECT_EQ(run(Action::start, VIR_DOMAIN_SHUTOFF).second, "create");
    EXPECT_EQ(run(Action::start, VIR_DOMAIN_CRASHED).second, "create");
    EXPECT_EQ(run(Action::start, VIR_DOMAIN_RUNNING).first.state, "running");
    EXPECT_EQ(run(Action::shutdown, VIR_DOMAIN_RUNNING).second, "shutdown");
    EXPECT_EQ(run(Action::shutdown_now, VIR_DOMAIN_RUNNING).second, "shutdown");
    EXPECT_EQ(run(Action::shutdown, VIR_DOMAIN_PAUSED).first.kind, Outcome::Kind::unchanged);
    EXPECT_EQ(run(Action::stop, VIR_DOMAIN_PAUSED).second, "destroy");
    EXPECT_EQ(run(Action::stop, VIR_DOMAIN_SHUTOFF).first.state, "shutoff");
    EXPECT_EQ(run(Action::reset, VIR_DOMAIN_BLOCKED).second, "reset");
    EXPECT_EQ(run(Action::reset, VIR_DOMAIN_SHUTDOWN).first.state, "in shutdown");
    EXPECT_EQ(run(Action::restart, VIR_DOMAIN_RUNNING).second, "reboot");
    EXPECT_EQ(run(Action::restart, VIR_DOMAIN_SHUTOFF).first.kind, Outcome::Kind::unchanged);
    fake.result = -1;
    const auto failed = run(Action::restart, VIR_DOMAIN_RUNNING).first;
    EXPECT_EQ(failed.error->args[0], "virDomainReboot");
    fake.result = 0;

    fake.state_fails = true;
    EXPECT_EQ(b->perform(vm, Action::start).error->args[0], "virDomainGetState");
    EXPECT_EQ(b->state(vm).error().args[0], "virDomainGetState");
    fake.state_fails = false;
    fake.lookup_fails = true;
    EXPECT_EQ(b->perform(vm, Action::start).error->args[0], "virDomainLookupByUUIDString");
    EXPECT_EQ(b->state(vm).error().args[0], "virDomainLookupByUUIDString");
    fake.lookup_fails = false;
    fake.domains[0].state = VIR_DOMAIN_RUNNING;
    EXPECT_EQ(*b->state(vm), "running");

    fake.open_fails = true;
    auto fresh = backend();
    EXPECT_EQ(fresh->perform(vm, Action::start).error->args[0], "virConnectOpen");
    EXPECT_EQ(fresh->state(vm).error().args[0], "virConnectOpen");
}

TEST_F(Libvirt, LoadLibrary)
{
    dl_api().dlopen = [](const char*, int) -> void* { return nullptr; };
    dl_api().dlerror = []() -> char* { return const_cast<char*>("no such file"); };
    EXPECT_EQ(load_libvirt().error().args, std::vector<std::string>{"no such file"});
    dl_api().dlerror = []() -> char* { return nullptr; };
    EXPECT_EQ(load_libvirt().error().args, std::vector<std::string>{"libvirt.so.0"});
    dl_api() = saved;
    dl_api().dlsym = [](void* lib, const char* name) -> void* {
        return std::strcmp(name, "virDomainReset") == 0 || std::strcmp(name, "virDomainReboot") == 0
                   ? nullptr
                   : ::dlsym(lib, name);
    };
    EXPECT_EQ(load_libvirt().error().args, std::vector<std::string>{"virDomainReset"});
    dl_api() = saved;
    EXPECT_TRUE(load_libvirt());
}

// Real libvirt.so.0 with its built-in test driver (TST-3).
TEST_F(Libvirt, TestDriver)
{
    LibvirtBackend b(load_libvirt, "test:///default");
    const auto list = b.list();
    ASSERT_TRUE(list) << list.error().args.back();
    ASSERT_EQ(list->size(), 1U);
    const auto& vm = (*list)[0];
    EXPECT_EQ(vm.name, "test");
    EXPECT_EQ(*b.state(vm), "running");
    EXPECT_EQ(b.perform(vm, Action::start).kind, Outcome::Kind::unchanged);
    EXPECT_EQ(b.perform(vm, Action::stop).kind, Outcome::Kind::executed);
    EXPECT_EQ(*b.state(vm), "shutoff");
    EXPECT_EQ(b.perform(vm, Action::start).kind, Outcome::Kind::executed);
    EXPECT_EQ(b.perform(vm, Action::reset).kind, Outcome::Kind::executed);
    EXPECT_EQ(b.perform(vm, Action::shutdown).kind, Outcome::Kind::executed);
    EXPECT_EQ(b.perform(Machine{"00000000-0000-0000-0000-000000000000", "x", {}}, Action::start).kind,
              Outcome::Kind::failed);
}

TEST(LibvirtPlatforms, Factory)
{
    FakeModuleHost host;
    auto module = make_libvirt_module(host);
    EXPECT_EQ(module->name(), "libvirt");
    ServiceConfig c = default_config();
    c.libvirt_enabled = false;
    module->configure(c);
    EXPECT_FALSE(module->supports(Target{}, Action::start, true));
    host.inline_worker.hold = true;
    c.libvirt_enabled = true;
    module->configure(c);
    EXPECT_TRUE(module->supports(Target{}, Action::start, true));
    module->stop();
}

#endif
