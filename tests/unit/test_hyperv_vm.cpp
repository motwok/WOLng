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

// The WMI adapter against real Hyper-V. Runs only in the test VM (TST-4): WOLNG_HYPERV_VM names the guest VM there,
// WOLNG_HYPERV_VM_BROKEN the error that a broken WMI of the VM must give.
#if defined(_WIN32)
#include "modules/hyperv/wmi_windows.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <thread>

using namespace wolng;

namespace {

std::string env(const char* name)
{
    const char* value = std::getenv(name);
    return value == nullptr ? std::string() : value;
}

std::unique_ptr<WmiSession> session()
{
    auto s = connect_wmi();
    if (!s) {
        ADD_FAILURE() << s.error().id << " " << (s.error().args.empty() ? "" : s.error().args[0]);
        return nullptr;
    }
    return std::move(*s);
}

WmiObject guest_system(WmiSession& s, const std::string& name)
{
    const auto found = s.query("SELECT * FROM Msvm_ComputerSystem WHERE ElementName = '" + name + "'");
    EXPECT_TRUE(found && found->size() == 1);
    return found && !found->empty() ? found->front() : WmiObject{};
}

// A hung WMI call ends the run instead of blocking it.
template <class F> auto within(std::chrono::seconds limit, F f)
{
    auto result = std::async(std::launch::async, std::move(f));
    if (result.wait_for(limit) != std::future_status::ready) {
        ADD_FAILURE() << "no answer within " << limit.count() << " s";
        std::fflush(nullptr);
        std::_Exit(3);
    }
    return result.get();
}

bool guest_answers(WmiSession& s, const std::string& id)
{
    const auto c = s.query("SELECT * FROM Msvm_ShutdownComponent WHERE SystemName = '" + id + "'");
    if (!c || c->empty()) {
        return false;
    }
    const auto status = c->front().number("OperationalStatus").value_or(0);
    return status == 2 || status == 3;
}

void wait_for(const std::function<bool()>& done, const char* what)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::minutes(5);
    while (!done()) {
        if (std::chrono::steady_clock::now() > end) {
            FAIL() << "timeout: " << what;
        }
        std::this_thread::sleep_for(std::chrono::seconds(2));
    }
}

struct HyperVVm : ::testing::Test {
    std::string guest = env("WOLNG_HYPERV_VM");
    void SetUp() override
    {
        if (guest.empty() || !env("WOLNG_HYPERV_VM_BROKEN").empty()) {
            GTEST_SKIP() << "only in the test VM";
        }
    }
};

} // namespace

TEST_F(HyperVVm, Queries)
{
    auto s = session();
    ASSERT_TRUE(s);
    const auto systems = s->query("SELECT * FROM Msvm_ComputerSystem");
    ASSERT_TRUE(systems);
    EXPECT_GE(systems->size(), 2U);
    // Every property type Hyper-V has: strings, booleans, integers, arrays of both, NULL.
    const auto settings = s->query("SELECT * FROM Msvm_VirtualSystemSettingData");
    ASSERT_TRUE(settings);
    EXPECT_FALSE(settings->empty());
    const auto vm = guest_system(*s, guest);
    EXPECT_FALSE(vm.path.empty());
    EXPECT_TRUE(vm.number("EnabledState"));

    const auto syntax = s->query("SELEC * FRM");
    ASSERT_FALSE(syntax);
    EXPECT_EQ(syntax.error().id, "err_wmi");
    const auto unknown = s->query("SELECT * FROM Msvm_NoSuchClass");
    ASSERT_FALSE(unknown);
    EXPECT_EQ(unknown.error().id, "err_wmi");
}

TEST_F(HyperVVm, CallErrors)
{
    auto s = session();
    ASSERT_TRUE(s);
    const auto vm = guest_system(*s, guest);
    const auto no_class =
        s->call("\\\\.\\root\\virtualization\\v2:Msvm_NoSuchClass.Name=\"x\"", "RequestStateChange", {});
    ASSERT_FALSE(no_class);
    EXPECT_EQ(no_class.error().args.at(0), "GetObject");
    const auto no_method = s->call(vm.path, "NoSuchMethod", {});
    ASSERT_FALSE(no_method);
    EXPECT_EQ(no_method.error().args.at(0), "GetMethod");
    const auto no_parameter = s->call(vm.path, "RequestStateChange", {{"NoSuchParameter", std::int64_t{2}}});
    ASSERT_FALSE(no_parameter);
    EXPECT_EQ(no_parameter.error().args.at(0), "Put");
    const std::string missing_vm = "\\\\.\\root\\virtualization\\v2:Msvm_ComputerSystem.CreationClassName="
                                   "\"Msvm_ComputerSystem\",Name=\"00000000-0000-0000-0000-000000000000\"";
    const auto no_vm = s->call(missing_vm, "RequestStateChange", {{"RequestedState", std::int64_t{2}}});
    ASSERT_FALSE(no_vm);
    EXPECT_EQ(no_vm.error().args.at(0), "ExecMethod");
    const auto no_job = s->wait_job(missing_vm);
    ASSERT_FALSE(no_job);
    EXPECT_EQ(no_job.error().args.at(0), "GetObject");
}

TEST_F(HyperVVm, WaitJobQueryRejected)
{
    auto s = session();
    ASSERT_TRUE(s);
    // InstanceID "Microsoft:<vm>\<port>": a single backslash is no valid WQL string.
    const auto ports = s->query("SELECT * FROM Msvm_SyntheticEthernetPortSettingData");
    ASSERT_TRUE(ports);
    ASSERT_FALSE(ports->empty());
    ASSERT_NE(ports->front().text("InstanceID").find('\\'), std::string::npos);
    const auto path = ports->front().path;
    const auto job = within(std::chrono::seconds(60), [&] { return s->wait_job(path); });
    ASSERT_FALSE(job);
    EXPECT_EQ(job.error().args.at(0), "ExecNotificationQuery");
}

TEST_F(HyperVVm, ApartmentAlreadySet)
{
    // CoInitializeEx of the session fails with RPC_E_CHANGED_MODE; COM stays usable.
    const auto works = within(std::chrono::seconds(60), [] {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        bool ok = false;
        {
            auto s = connect_wmi();
            ok = s && static_cast<bool>((*s)->query("SELECT Name FROM Msvm_ComputerSystem"));
        }
        CoUninitialize();
        return ok;
    });
    EXPECT_TRUE(works);
}

TEST_F(HyperVVm, Actions)
{
    HyperVBackend backend(connect_hyperv);
    const auto machines = backend.list();
    ASSERT_TRUE(machines);
    const Machine* vm = nullptr;
    for (const auto& m : *machines) {
        if (m.name == guest) {
            vm = &m;
        }
    }
    ASSERT_NE(vm, nullptr);
    EXPECT_FALSE(vm->macs.empty());
    auto s = session();
    ASSERT_TRUE(s);
    const auto is = [&](const char* state) {
        const auto now = backend.state(*vm);
        return now && *now == state;
    };
    ASSERT_TRUE(is("off"));
    const auto executed = [](const Outcome& o) {
        EXPECT_EQ(o.kind, Outcome::Kind::executed) << (o.error ? o.error->id : "") << " " << o.state;
    };

    executed(within(std::chrono::seconds(300), [&] { return backend.perform(*vm, Action::start); }));
    wait_for([&] { return guest_answers(*s, vm->id); }, "guest up");
    executed(within(std::chrono::seconds(300), [&] { return backend.perform(*vm, Action::restart); }));
    std::this_thread::sleep_for(std::chrono::seconds(5));
    wait_for([&] { return guest_answers(*s, vm->id); }, "guest up after restart");
    executed(within(std::chrono::seconds(300), [&] { return backend.perform(*vm, Action::shutdown); }));
    wait_for([&] { return is("off"); }, "guest off");

    executed(within(std::chrono::seconds(300), [&] { return backend.perform(*vm, Action::start); }));
    executed(within(std::chrono::seconds(300), [&] { return backend.perform(*vm, Action::reset); }));
    executed(within(std::chrono::seconds(300), [&] { return backend.perform(*vm, Action::stop); }));
    EXPECT_TRUE(is("off"));
}

// Ends the WMI service while a job is awaited: the event query breaks off.
TEST_F(HyperVVm, WaitJobInterrupted)
{
    if (env("WOLNG_HYPERV_VM_INTERRUPT").empty()) {
        GTEST_SKIP() << "ends the WMI service; the driver runs it last";
    }
    auto s = session();
    ASSERT_TRUE(s);
    const auto service = s->query("SELECT * FROM Msvm_ImageManagementService");
    ASSERT_TRUE(service && !service->empty());
    const std::string disk = "C:\\wolng-big.vhdx";
    std::remove(disk.c_str());
    const std::string settings =
        "<INSTANCE CLASSNAME=\"Msvm_VirtualHardDiskSettingData\">"
        "<PROPERTY NAME=\"Type\" TYPE=\"uint16\"><VALUE>2</VALUE></PROPERTY>"
        "<PROPERTY NAME=\"Format\" TYPE=\"uint16\"><VALUE>3</VALUE></PROPERTY>"
        "<PROPERTY NAME=\"Path\" TYPE=\"string\"><VALUE>" +
        disk +
        "</VALUE></PROPERTY>"
        "<PROPERTY NAME=\"MaxInternalSize\" TYPE=\"uint64\"><VALUE>21474836480</VALUE></PROPERTY>"
        "</INSTANCE>";
    const auto out = s->call(service->front().path, "CreateVirtualHardDisk", {{"VirtualDiskSettingData", settings}});
    ASSERT_TRUE(out);
    ASSERT_EQ(out->number("ReturnValue").value_or(-1), 4096);
    std::thread stopper([] {
        std::this_thread::sleep_for(std::chrono::seconds(5));
        std::system("taskkill /F /FI \"SERVICES eq Winmgmt\" >nul 2>&1");
    });
    const auto job = within(std::chrono::seconds(240), [&] { return s->wait_job(out->text("Job")); });
    stopper.join();
    ASSERT_FALSE(job);
    EXPECT_EQ(job.error().args.at(0), "ExecNotificationQuery");
    // The session is dead now: the next query fails at once.
    const auto after = s->query("SELECT Name FROM Msvm_ComputerSystem");
    ASSERT_FALSE(after);
    EXPECT_EQ(after.error().args.at(0), "ExecQuery");
}

// The driver breaks WMI in the VM before each run of this test.
TEST(HyperVVmBroken, Connect)
{
    const auto expected = env("WOLNG_HYPERV_VM_BROKEN");
    if (expected.empty()) {
        GTEST_SKIP() << "only in the test VM";
    }
    const auto s = within(std::chrono::seconds(120), [] { return connect_wmi(); });
    ASSERT_FALSE(s);
    if (expected == "err_hyperv_missing") {
        EXPECT_EQ(s.error().id, expected);
    } else {
        EXPECT_EQ(s.error().id, "err_wmi");
        EXPECT_EQ(s.error().args.at(0), expected);
    }
}
#endif
