// SPDX-License-Identifier: AGPL-3.0-or-later
#include "hyperv/hyperv_backend.hpp"
#include "unit/fakes.hpp"

#if defined(_WIN32)
#include "platform/windows/api.hpp"
#endif

#include <gtest/gtest.h>

using namespace wolng;
using namespace wolng::test;

namespace {

const std::string vssd_query = "SELECT InstanceID, VirtualSystemIdentifier FROM Msvm_VirtualSystemSettingData "
                               "WHERE VirtualSystemType = 'Microsoft:Hyper-V:System:Realized'";
const std::string systems_query = "SELECT Name, ElementName FROM Msvm_ComputerSystem";
const std::string synthetic_query = "SELECT InstanceID, Address FROM Msvm_SyntheticEthernetPortSettingData";
const std::string emulated_query = "SELECT InstanceID, Address FROM Msvm_EmulatedEthernetPortSettingData";
const std::string vm_query = "SELECT * FROM Msvm_ComputerSystem WHERE Name = 'AAAA-1'";
const std::string shutdown_query = "SELECT * FROM Msvm_ShutdownComponent WHERE SystemName = 'AAAA-1'";

WmiObject object(std::string path, std::map<std::string, WmiValue> props)
{
    return WmiObject{std::move(path), std::move(props)};
}

struct Wmi {
    std::map<std::string, Expected<std::vector<WmiObject>>> answers;
    Expected<WmiObject> call_result = object("", {{"ReturnValue", std::int64_t{0}}});
    Expected<WmiObject> job = object("job", {{"JobState", std::int64_t{7}}});
    std::vector<std::string> calls;
    bool connect_fails = false;
};

class FakeSession : public WmiSession {
public:
    explicit FakeSession(Wmi& wmi) : wmi_(wmi) {}
    Expected<std::vector<WmiObject>> query(const std::string& wql) override
    {
        const auto it = wmi_.answers.find(wql);
        return it == wmi_.answers.end() ? Expected<std::vector<WmiObject>>(make_error("err_wmi", {wql, "x"}))
                                        : it->second;
    }
    Expected<WmiObject> call(const std::string& path, const std::string& method, const WmiArgs& in) override
    {
        std::string text = path + " " + method;
        for (const auto& [name, value] : in) {
            text += " " + name + "=";
            if (const auto* s = std::get_if<std::string>(&value)) {
                text += *s;
            } else if (const auto* b = std::get_if<bool>(&value)) {
                text += *b ? "true" : "false";
            } else {
                text += std::to_string(std::get<std::int64_t>(value));
            }
        }
        wmi_.calls.push_back(text);
        return wmi_.call_result;
    }
    Expected<WmiObject> wait_job(const std::string& path) override
    {
        wmi_.calls.push_back("wait " + path);
        return wmi_.job;
    }

private:
    Wmi& wmi_;
};

struct HyperV : ::testing::Test {
    Wmi wmi;
    HyperVBackend backend{[this]() -> Expected<std::unique_ptr<WmiSession>> {
        if (wmi.connect_fails) {
            return make_error("err_hyperv_missing");
        }
        return std::unique_ptr<WmiSession>(std::make_unique<FakeSession>(wmi));
    }};
    Machine vm{"AAAA-1", "web", {}};

    void vm_state(std::int64_t state)
    {
        wmi.answers.insert_or_assign(vm_query, std::vector<WmiObject>{object("cs-path", {{"EnabledState", state}})});
    }
    void shutdown_component(std::int64_t state, WmiValue status = std::vector<std::int64_t>{2})
    {
        wmi.answers.insert_or_assign(
            shutdown_query,
            std::vector<WmiObject>{object("sc-path", {{"EnabledState", state}, {"OperationalStatus", status}})});
    }
};

Mac m(const char* text)
{
    return *parse_mac(text);
}

} // namespace

TEST(HyperVHelpers, ObjectsAndStates)
{
    const auto o = object("p", {{"a", std::string("x")}, {"b", std::int64_t{5}}, {"c", true}, {"d", std::monostate{}}});
    EXPECT_EQ(o.text("a"), "x");
    EXPECT_EQ(o.text("b"), "");
    EXPECT_EQ(o.text("z"), "");
    EXPECT_EQ(o.number("b"), std::optional<std::int64_t>(5));
    EXPECT_FALSE(o.number("a"));
    EXPECT_FALSE(o.number("z"));
    const auto l = object("p", {{"e", std::vector<std::int64_t>{12, 5}}, {"f", std::vector<std::int64_t>{}}});
    EXPECT_EQ(l.number("e"), std::optional<std::int64_t>(12));
    EXPECT_FALSE(l.number("f"));
    EXPECT_EQ(l.text("e"), "");
    const std::vector<std::pair<std::int64_t, std::string>> names{
        {2, "running"},    {3, "off"},          {6, "saved"},        {32769, "saved"},
        {32768, "paused"}, {10, "starting"},    {32770, "starting"}, {32771, "snapshotting"},
        {32773, "saving"}, {32774, "stopping"}, {32776, "pausing"},  {32777, "resuming"},
        {0, "state 0"}};
    for (const auto& [state, name] : names) {
        EXPECT_EQ(hyperv_state_name(state), name);
    }
}

TEST_F(HyperV, List)
{
    wmi.answers.insert_or_assign(
        vssd_query, std::vector<WmiObject>{object("", {{"InstanceID", std::string("Microsoft:AAAA-1")},
                                                       {"VirtualSystemIdentifier", std::string("aaaa-1")}}),
                                           object("", {{"InstanceID", std::string("Microsoft:BBBB-2")},
                                                       {"VirtualSystemIdentifier", std::string("BBBB-2")}}),
                                           object("", {{"InstanceID", std::string("Microsoft:CCCC-3")},
                                                       {"VirtualSystemIdentifier", std::string("CCCC-3")}})});
    wmi.answers.insert_or_assign(
        systems_query, std::vector<WmiObject>{
                           object("", {{"Name", std::string("AAAA-1")}, {"ElementName", std::string("web")}}),
                           object("", {{"Name", std::string("BBBB-2")}, {"ElementName", std::string("db")}}),
                           object("", {{"Name", std::string("HOSTNAME")}, {"ElementName", std::string("HOSTNAME")}})});
    wmi.answers.insert_or_assign(
        synthetic_query,
        std::vector<WmiObject>{
            object("", {{"InstanceID", std::string("Microsoft:aaaa-1\\D1")}, {"Address", std::string("00155D000001")}}),
            object("", {{"InstanceID", std::string("Microsoft:AAAA-1\\D2")}, {"Address", std::string("00155D000001")}}),
            object("", {{"InstanceID", std::string("Microsoft:AAAA-1\\D3")}, {"Address", std::string("000000000000")}}),
            object("",
                   {{"InstanceID", std::string("Microsoft:SNAPSHOT\\D1")}, {"Address", std::string("00155D000009")}}),
            object("", {{"InstanceID", std::string("Microsoft:CCCC-3\\D1")}, {"Address", std::string("00155D000008")}}),
            object("", {{"InstanceID", std::string("Microsoft:AAAA-1\\D4")}, {"Address", std::string("bad")}})});
    wmi.answers.insert_or_assign(emulated_query,
                                 std::vector<WmiObject>{object("", {{"InstanceID", std::string("Microsoft:AAAA-1\\E1")},
                                                                    {"Address", std::string("00155D000002")}})});
    const auto list = backend.list();
    ASSERT_TRUE(list);
    ASSERT_EQ(list->size(), 2U);
    EXPECT_EQ((*list)[0], (Machine{"AAAA-1", "web", {m("00:15:5D:00:00:01"), m("00:15:5D:00:00:02")}}));
    EXPECT_EQ((*list)[1], (Machine{"BBBB-2", "db", {}}));

    wmi.answers.erase(emulated_query);
    EXPECT_EQ(backend.list().error().id, "err_wmi");
    wmi.answers.erase(synthetic_query);
    EXPECT_FALSE(backend.list());
    wmi.answers.erase(systems_query);
    EXPECT_FALSE(backend.list());
    wmi.answers.erase(vssd_query);
    EXPECT_FALSE(backend.list());
    wmi.connect_fails = true;
    EXPECT_EQ(backend.list().error().id, "err_hyperv_missing");
}

TEST_F(HyperV, StateChanges)
{
    vm_state(3);
    EXPECT_EQ(backend.perform(vm, Action::start).kind, Outcome::Kind::executed);
    EXPECT_EQ(wmi.calls.back(), "cs-path RequestStateChange RequestedState=2");
    for (const std::int64_t state : {6, 32768, 32769}) {
        vm_state(state);
        EXPECT_EQ(backend.perform(vm, Action::start).kind, Outcome::Kind::executed);
    }
    vm_state(2);
    EXPECT_EQ(backend.perform(vm, Action::start).state, "running");
    EXPECT_EQ(backend.perform(vm, Action::stop).kind, Outcome::Kind::executed);
    EXPECT_EQ(wmi.calls.back(), "cs-path RequestStateChange RequestedState=3");
    vm_state(32768);
    EXPECT_EQ(backend.perform(vm, Action::reset).kind, Outcome::Kind::executed);
    EXPECT_EQ(wmi.calls.back(), "cs-path RequestStateChange RequestedState=11");
    EXPECT_EQ(backend.perform(vm, Action::shutdown).state, "paused");
    vm_state(3);
    EXPECT_EQ(backend.perform(vm, Action::stop).state, "off");

    // Jobs (HV-5) and return values.
    vm_state(3);
    wmi.call_result = object("", {{"ReturnValue", std::int64_t{4096}}, {"Job", std::string("job-path")}});
    EXPECT_EQ(backend.perform(vm, Action::start).kind, Outcome::Kind::executed);
    EXPECT_EQ(wmi.calls.back(), "wait job-path");
    wmi.job = object("job", {{"JobState", std::int64_t{10}},
                             {"ErrorCode", std::int64_t{32768}},
                             {"ErrorDescription", std::string("broken")}});
    const auto failed = backend.perform(vm, Action::start);
    EXPECT_EQ(failed.error->id, "err_hyperv_job");
    EXPECT_EQ(failed.error->args, (std::vector<std::string>{"RequestStateChange", "32768", "broken"}));
    wmi.job = make_error("err_wmi", {"GetObject", "x"});
    EXPECT_EQ(backend.perform(vm, Action::start).error->id, "err_wmi");
    wmi.call_result = object("", {{"ReturnValue", std::int64_t{32775}}});
    EXPECT_EQ(backend.perform(vm, Action::start).error->args,
              (std::vector<std::string>{"RequestStateChange", "32775"}));
    wmi.call_result = object("", {});
    EXPECT_EQ(backend.perform(vm, Action::start).error->args[1], "-1");
    wmi.call_result = make_error("err_wmi", {"ExecMethod", "x"});
    EXPECT_EQ(backend.perform(vm, Action::start).error->id, "err_wmi");
}

TEST_F(HyperV, ShutdownComponent)
{
    vm_state(2);
    shutdown_component(2);
    EXPECT_EQ(backend.perform(vm, Action::shutdown).kind, Outcome::Kind::executed);
    EXPECT_EQ(wmi.calls.back(), "sc-path InitiateShutdown Force=true Reason=WOLng");
    EXPECT_EQ(backend.perform(vm, Action::shutdown_now).kind, Outcome::Kind::executed);
    EXPECT_EQ(backend.perform(vm, Action::restart).kind, Outcome::Kind::executed);
    EXPECT_EQ(wmi.calls.back(), "sc-path InitiateReboot Force=true Reason=WOLng");
    shutdown_component(2, std::vector<std::int64_t>{3});
    EXPECT_EQ(backend.perform(vm, Action::shutdown).kind, Outcome::Kind::executed);
    const auto calls = wmi.calls.size();
    shutdown_component(2, std::vector<std::int64_t>{12});
    const auto no_contact = backend.perform(vm, Action::shutdown_now);
    EXPECT_EQ(no_contact.reason, "no_shutdown_component");
    EXPECT_EQ(no_contact.error->id, "err_hyperv_no_shutdown");
    EXPECT_EQ(wmi.calls.size(), calls);
    shutdown_component(2, std::monostate{});
    EXPECT_EQ(backend.perform(vm, Action::restart).reason, "no_shutdown_component");
    shutdown_component(3);
    const auto off = backend.perform(vm, Action::shutdown);
    EXPECT_EQ(off.reason, "no_shutdown_component");
    EXPECT_EQ(off.error->id, "err_hyperv_no_shutdown");
    wmi.answers.insert_or_assign(shutdown_query, std::vector<WmiObject>{});
    EXPECT_EQ(backend.perform(vm, Action::restart).reason, "no_shutdown_component");
    wmi.answers.erase(shutdown_query);
    EXPECT_EQ(backend.perform(vm, Action::restart).error->id, "err_wmi");
}

TEST_F(HyperV, LookupAndState)
{
    vm_state(2);
    EXPECT_EQ(*backend.state(vm), "running");
    EXPECT_EQ(backend.perform(Machine{"AAAA'; --", "", {}}, Action::start).error->id, "err_hyperv_vm");
    EXPECT_EQ(backend.state(Machine{"", "", {}}).error().id, "err_hyperv_vm");
    wmi.answers.insert_or_assign(vm_query, std::vector<WmiObject>{});
    EXPECT_EQ(backend.state(vm).error().id, "err_hyperv_vm");
    wmi.answers.erase(vm_query);
    EXPECT_EQ(backend.perform(vm, Action::start).error->id, "err_wmi");
    wmi.connect_fails = true;
    EXPECT_EQ(backend.perform(vm, Action::start).error->id, "err_hyperv_missing");
    EXPECT_EQ(backend.state(vm).error().id, "err_hyperv_missing");
}

#if defined(_WIN32)
TEST(HyperVPlatforms, Factory)
{
    FakeLoop loop;
    CaptureSink sink;
    Logger log(sink);
    class NoRunner : public ProcessRunner {
    public:
        void run(const std::vector<std::string>&, std::chrono::seconds, std::function<void(ProcessResult)>) override {}
        void run_as(const std::string&, const std::vector<std::string>&, std::chrono::seconds,
                    std::function<void(ProcessResult)>) override
        {
        }
    } runner;
    const PlatformDeps deps{loop, runner, log, thread_worker()};
    ServiceConfig c = default_config();
    const auto on = hyperv_platforms(c, deps);
    ASSERT_EQ(on.size(), 1U);
    EXPECT_EQ(on[0]->name(), "hyperv");
    c.hyperv_enabled = false;
    EXPECT_TRUE(hyperv_platforms(c, deps).empty());
}
#endif

#if defined(_WIN32)
namespace {

BOOL WINAPI sid_fails(WELL_KNOWN_SID_TYPE, PSID, PSID, DWORD*)
{
    return FALSE;
}

BOOL WINAPI not_member(HANDLE, PSID, PBOOL is)
{
    *is = FALSE;
    return TRUE;
}

BOOL WINAPI member(HANDLE, PSID, PBOOL is)
{
    *is = TRUE;
    return TRUE;
}

} // namespace

TEST(HyperVPlatforms, Access)
{
    auto& api = win_api();
    const WinApi saved = api;
    api.CreateWellKnownSid = sid_fails;
    EXPECT_EQ(connect_hyperv().error().id, "err_hyperv_access");
    api = saved;
    api.CheckTokenMembership = not_member;
    EXPECT_EQ(connect_hyperv().error().id, "err_hyperv_access");
    api.CheckTokenMembership = member;
    const auto session = connect_hyperv();
    EXPECT_TRUE(session || session.error().id != "err_hyperv_access");
    api = saved;
}
#endif
