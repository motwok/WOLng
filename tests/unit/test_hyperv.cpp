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

#include "modules/hyperv/hyperv_backend.hpp"
#include "unit/fakes.hpp"

#if defined(_WIN32)
#include "modules/hyperv/wmi_windows.hpp"
#include "platform/windows/api.hpp"
#include <wbemidl.h>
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
    FakeModuleHost host;
    auto module = make_hyperv_module(host);
    EXPECT_EQ(module->name(), "hyperv");
    ServiceConfig c = default_config();
    c.hyperv_enabled = false;
    module->configure(c);
    EXPECT_FALSE(module->supports(Target{}, Action::start, true));
    host.inline_worker.hold = true;
    c.hyperv_enabled = true;
    module->configure(c);
    EXPECT_TRUE(module->supports(Target{}, Action::start, true));
    module->stop();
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

#if defined(_WIN32)
namespace {

// Records of 8 bytes whose copy fails: SafeArrayGetElement then fails.
class FailingRecord final : public IRecordInfo {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override
    {
        if (riid == IID_IUnknown || riid == IID_IRecordInfo) {
            *out = this;
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE RecordInit(PVOID) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE RecordClear(PVOID) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE RecordCopy(PVOID, PVOID) override { return E_FAIL; }
    HRESULT STDMETHODCALLTYPE GetGuid(GUID*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetName(BSTR*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetSize(ULONG* size) override
    {
        *size = 8;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetTypeInfo(ITypeInfo**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetField(PVOID, LPCOLESTR, VARIANT*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetFieldNoCopy(PVOID, LPCOLESTR, VARIANT*, PVOID*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE PutField(ULONG, PVOID, LPCOLESTR, VARIANT*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE PutFieldNoCopy(ULONG, PVOID, LPCOLESTR, VARIANT*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetFieldNames(ULONG*, BSTR*) override { return E_NOTIMPL; }
    BOOL STDMETHODCALLTYPE IsMatchingType(IRecordInfo*) override { return FALSE; }
    PVOID STDMETHODCALLTYPE RecordCreate() override { return nullptr; }
    HRESULT STDMETHODCALLTYPE RecordCreateCopy(PVOID, PVOID*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE RecordDestroy(PVOID) override { return S_OK; }
};

VARIANT scalar(VARTYPE type, std::int64_t value)
{
    VARIANT v;
    VariantInit(&v);
    v.vt = type;
    v.llVal = value;
    return v;
}

VARIANT array_of(VARTYPE type, const std::vector<std::int64_t>& values)
{
    VARIANT v;
    VariantInit(&v);
    v.vt = static_cast<VARTYPE>(VT_ARRAY | type);
    v.parray = SafeArrayCreateVector(type, 0, static_cast<ULONG>(values.size()));
    for (LONG i = 0; i < static_cast<LONG>(values.size()); ++i) {
        auto value = values[static_cast<std::size_t>(i)];
        SafeArrayPutElement(v.parray, &i, &value);
    }
    return v;
}

} // namespace

TEST(HyperVWmiValue, Scalars)
{
    VARIANT text;
    VariantInit(&text);
    text.vt = VT_BSTR;
    text.bstrVal = SysAllocString(L"vm");
    EXPECT_EQ(wmi_value(text), WmiValue(std::string("vm")));
    VariantClear(&text);

    VARIANT flag = scalar(VT_BOOL, 0);
    flag.boolVal = VARIANT_TRUE;
    EXPECT_EQ(wmi_value(flag), WmiValue(true));
    flag.boolVal = VARIANT_FALSE;
    EXPECT_EQ(wmi_value(flag), WmiValue(false));

    EXPECT_EQ(wmi_value(scalar(VT_I4, 2)), WmiValue(std::int64_t{2}));
    EXPECT_EQ(wmi_value(scalar(VT_UI1, 7)), WmiValue(std::int64_t{7}));
    EXPECT_EQ(wmi_value(scalar(VT_UI8, 9)), WmiValue(std::int64_t{9}));
    EXPECT_EQ(wmi_value(scalar(VT_NULL, 0)), WmiValue(std::monostate{}));
}

TEST(HyperVWmiValue, Arrays)
{
    VARIANT numbers = array_of(VT_I4, {2, 3});
    EXPECT_EQ(wmi_value(numbers), WmiValue(std::vector<std::int64_t>{2, 3}));
    VariantClear(&numbers);

    VARIANT texts;
    VariantInit(&texts);
    texts.vt = VT_ARRAY | VT_BSTR;
    texts.parray = SafeArrayCreateVector(VT_BSTR, 0, 1);
    EXPECT_EQ(wmi_value(texts), WmiValue(std::monostate{}));
    VariantClear(&texts);

    VARIANT missing;
    VariantInit(&missing);
    missing.vt = VT_ARRAY | VT_I4;
    missing.parray = nullptr;
    EXPECT_EQ(wmi_value(missing), WmiValue(std::monostate{}));

    SAFEARRAYBOUND bounds[2] = {{1, 0}, {1, 0}};
    VARIANT square;
    VariantInit(&square);
    square.vt = VT_ARRAY | VT_I4;
    square.parray = SafeArrayCreate(VT_I4, 2, bounds);
    EXPECT_EQ(wmi_value(square), WmiValue(std::monostate{}));
    VariantClear(&square);

    FailingRecord record;
    SAFEARRAYBOUND one{1, 0};
    VARIANT records;
    VariantInit(&records);
    records.vt = VT_ARRAY | VT_I8;
    records.parray = SafeArrayCreateEx(VT_RECORD, 1, &one, &record);
    EXPECT_EQ(wmi_value(records), WmiValue(std::monostate{}));
    SafeArrayDestroy(records.parray);
}
#endif

#if defined(_WIN32)
namespace {

// Fake WMI behind CoCreateInstance for the failures real WMI never gives. The objects live on the stack;
// reference counting is not needed.
#define WOLNG_NOT_IMPLEMENTED(...)                                                                                     \
    HRESULT STDMETHODCALLTYPE __VA_ARGS__ override                                                                     \
    {                                                                                                                  \
        return E_NOTIMPL;                                                                                              \
    }

class FakeObject final : public IWbemClassObject {
public:
    bool begin_fails = false;
    FakeObject* in_parameters = nullptr; // GetMethod
    bool spawn_fails = false;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override
    {
        if (riid == IID_IUnknown || riid == IID_IWbemClassObject) {
            *out = this;
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE Get(LPCWSTR, LONG, VARIANT* value, CIMTYPE*, LONG*) override
    {
        if (value != nullptr) {
            VariantInit(value);
            value->vt = VT_NULL;
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE BeginEnumeration(LONG) override { return begin_fails ? E_FAIL : S_OK; }
    HRESULT STDMETHODCALLTYPE Next(LONG, BSTR*, VARIANT*, CIMTYPE*, LONG*) override { return WBEM_S_NO_MORE_DATA; }
    HRESULT STDMETHODCALLTYPE EndEnumeration() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SpawnInstance(LONG, IWbemClassObject** out) override
    {
        *out = nullptr;
        return spawn_fails ? E_FAIL : E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE GetMethod(LPCWSTR, LONG, IWbemClassObject** in, IWbemClassObject** out) override
    {
        *in = in_parameters;
        if (out != nullptr) {
            *out = nullptr;
        }
        return S_OK;
    }
    WOLNG_NOT_IMPLEMENTED(GetQualifierSet(IWbemQualifierSet**))
    WOLNG_NOT_IMPLEMENTED(Put(LPCWSTR, LONG, VARIANT*, CIMTYPE))
    WOLNG_NOT_IMPLEMENTED(Delete(LPCWSTR))
    WOLNG_NOT_IMPLEMENTED(GetNames(LPCWSTR, LONG, VARIANT*, SAFEARRAY**))
    WOLNG_NOT_IMPLEMENTED(GetPropertyQualifierSet(LPCWSTR, IWbemQualifierSet**))
    WOLNG_NOT_IMPLEMENTED(Clone(IWbemClassObject**))
    WOLNG_NOT_IMPLEMENTED(GetObjectText(LONG, BSTR*))
    WOLNG_NOT_IMPLEMENTED(SpawnDerivedClass(LONG, IWbemClassObject**))
    WOLNG_NOT_IMPLEMENTED(CompareTo(LONG, IWbemClassObject*))
    WOLNG_NOT_IMPLEMENTED(GetPropertyOrigin(LPCWSTR, BSTR*))
    WOLNG_NOT_IMPLEMENTED(InheritsFrom(LPCWSTR))
    WOLNG_NOT_IMPLEMENTED(PutMethod(LPCWSTR, LONG, IWbemClassObject*, IWbemClassObject*))
    WOLNG_NOT_IMPLEMENTED(DeleteMethod(LPCWSTR))
    WOLNG_NOT_IMPLEMENTED(BeginMethodEnumeration(LONG))
    WOLNG_NOT_IMPLEMENTED(NextMethod(LONG, BSTR*, IWbemClassObject**, IWbemClassObject**))
    WOLNG_NOT_IMPLEMENTED(EndMethodEnumeration())
    WOLNG_NOT_IMPLEMENTED(GetMethodQualifierSet(LPCWSTR, IWbemQualifierSet**))
    WOLNG_NOT_IMPLEMENTED(GetMethodOrigin(LPCWSTR, BSTR*))
};

// Yields its object on every Next.
class FakeEnum final : public IEnumWbemClassObject {
public:
    FakeObject* object = nullptr;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override
    {
        if (riid == IID_IUnknown || riid == IID_IEnumWbemClassObject) {
            *out = this;
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE Next(LONG, ULONG, IWbemClassObject** objects, ULONG* count) override
    {
        objects[0] = object;
        *count = 1;
        return S_OK;
    }
    WOLNG_NOT_IMPLEMENTED(Reset())
    WOLNG_NOT_IMPLEMENTED(NextAsync(ULONG, IWbemObjectSink*))
    WOLNG_NOT_IMPLEMENTED(Clone(IEnumWbemClassObject**))
    WOLNG_NOT_IMPLEMENTED(Skip(LONG, ULONG))
};

class FakeServices final : public IWbemServices, public IClientSecurity {
public:
    bool secure = true; // without IClientSecurity, CoSetProxyBlanket fails
    FakeEnum* found = nullptr;
    FakeEnum* events = nullptr;
    FakeObject* object = nullptr; // GetObject

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override
    {
        if (riid == IID_IUnknown || riid == IID_IWbemServices) {
            *out = static_cast<IWbemServices*>(this);
            return S_OK;
        }
        if (riid == IID_IClientSecurity && secure) {
            *out = static_cast<IClientSecurity*>(this);
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE SetBlanket(IUnknown*, DWORD, DWORD, OLECHAR*, DWORD, DWORD, void*, DWORD) override
    {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE QueryBlanket(IUnknown*, DWORD*, DWORD*, OLECHAR**, DWORD*, DWORD*, void**,
                                           DWORD*) override
    {
        return E_NOTIMPL;
    }
    WOLNG_NOT_IMPLEMENTED(CopyProxy(IUnknown*, IUnknown**))
    HRESULT STDMETHODCALLTYPE ExecQuery(BSTR, BSTR, LONG, IWbemContext*, IEnumWbemClassObject** out) override
    {
        *out = found;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ExecNotificationQuery(BSTR, BSTR, LONG, IWbemContext*,
                                                    IEnumWbemClassObject** out) override
    {
        *out = events;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetObject(BSTR, LONG, IWbemContext*, IWbemClassObject** out, IWbemCallResult**) override
    {
        *out = object;
        return S_OK;
    }
    WOLNG_NOT_IMPLEMENTED(OpenNamespace(const BSTR, LONG, IWbemContext*, IWbemServices**, IWbemCallResult**))
    WOLNG_NOT_IMPLEMENTED(CancelAsyncCall(IWbemObjectSink*))
    WOLNG_NOT_IMPLEMENTED(QueryObjectSink(LONG, IWbemObjectSink**))
    WOLNG_NOT_IMPLEMENTED(GetObjectAsync(const BSTR, LONG, IWbemContext*, IWbemObjectSink*))
    WOLNG_NOT_IMPLEMENTED(PutClass(IWbemClassObject*, LONG, IWbemContext*, IWbemCallResult**))
    WOLNG_NOT_IMPLEMENTED(PutClassAsync(IWbemClassObject*, LONG, IWbemContext*, IWbemObjectSink*))
    WOLNG_NOT_IMPLEMENTED(DeleteClass(const BSTR, LONG, IWbemContext*, IWbemCallResult**))
    WOLNG_NOT_IMPLEMENTED(DeleteClassAsync(const BSTR, LONG, IWbemContext*, IWbemObjectSink*))
    WOLNG_NOT_IMPLEMENTED(CreateClassEnum(const BSTR, LONG, IWbemContext*, IEnumWbemClassObject**))
    WOLNG_NOT_IMPLEMENTED(CreateClassEnumAsync(const BSTR, LONG, IWbemContext*, IWbemObjectSink*))
    WOLNG_NOT_IMPLEMENTED(PutInstance(IWbemClassObject*, LONG, IWbemContext*, IWbemCallResult**))
    WOLNG_NOT_IMPLEMENTED(PutInstanceAsync(IWbemClassObject*, LONG, IWbemContext*, IWbemObjectSink*))
    WOLNG_NOT_IMPLEMENTED(DeleteInstance(const BSTR, LONG, IWbemContext*, IWbemCallResult**))
    WOLNG_NOT_IMPLEMENTED(DeleteInstanceAsync(const BSTR, LONG, IWbemContext*, IWbemObjectSink*))
    WOLNG_NOT_IMPLEMENTED(CreateInstanceEnum(const BSTR, LONG, IWbemContext*, IEnumWbemClassObject**))
    WOLNG_NOT_IMPLEMENTED(CreateInstanceEnumAsync(const BSTR, LONG, IWbemContext*, IWbemObjectSink*))
    WOLNG_NOT_IMPLEMENTED(ExecQueryAsync(const BSTR, const BSTR, LONG, IWbemContext*, IWbemObjectSink*))
    WOLNG_NOT_IMPLEMENTED(ExecNotificationQueryAsync(const BSTR, const BSTR, LONG, IWbemContext*, IWbemObjectSink*))
    WOLNG_NOT_IMPLEMENTED(ExecMethod(const BSTR, const BSTR, LONG, IWbemContext*, IWbemClassObject*, IWbemClassObject**,
                                     IWbemCallResult**))
    WOLNG_NOT_IMPLEMENTED(ExecMethodAsync(const BSTR, const BSTR, LONG, IWbemContext*, IWbemClassObject*,
                                          IWbemObjectSink*))
};

class FakeLocator final : public IWbemLocator {
public:
    FakeServices* services = nullptr;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override
    {
        if (riid == IID_IUnknown || riid == IID_IWbemLocator) {
            *out = this;
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE ConnectServer(const BSTR, const BSTR, const BSTR, const BSTR, LONG, const BSTR,
                                            IWbemContext*, IWbemServices** out) override
    {
        *out = services;
        return S_OK;
    }
};

#undef WOLNG_NOT_IMPLEMENTED

FakeLocator* fake_locator = nullptr;

HRESULT WINAPI create_fake(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID* out)
{
    *out = static_cast<IWbemLocator*>(fake_locator);
    return S_OK;
}

struct FakeWmi : ::testing::Test {
    FakeObject object;
    FakeObject in_parameters;
    FakeEnum found;
    FakeEnum events;
    FakeServices services;
    FakeLocator locator;
    WinApi saved = win_api();

    void SetUp() override
    {
        found.object = &object;
        events.object = &object;
        services.found = &found;
        services.events = &events;
        services.object = &object;
        locator.services = &services;
        fake_locator = &locator;
        win_api().CoCreateInstance = create_fake;
    }
    void TearDown() override { win_api() = saved; }

    std::unique_ptr<WmiSession> session()
    {
        auto s = connect_wmi();
        EXPECT_TRUE(s);
        return s ? std::move(*s) : nullptr;
    }
};

} // namespace

TEST_F(FakeWmi, ProxyBlanketFails)
{
    services.secure = false;
    const auto s = connect_wmi();
    ASSERT_FALSE(s);
    EXPECT_EQ(s.error().args.at(0), "CoSetProxyBlanket");
}

TEST_F(FakeWmi, EnumerationFails)
{
    object.begin_fails = true;
    auto s = session();
    ASSERT_TRUE(s);
    const auto result = s->query("SELECT * FROM Msvm_ComputerSystem");
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().args.at(0), "BeginEnumeration");
}

TEST_F(FakeWmi, SpawnInstanceFails)
{
    in_parameters.spawn_fails = true;
    object.in_parameters = &in_parameters;
    auto s = session();
    ASSERT_TRUE(s);
    const auto out =
        s->call("\\\\.\\root\\virtualization\\v2:Msvm_ComputerSystem.Name=\"x\"", "RequestStateChange", {});
    ASSERT_FALSE(out);
    EXPECT_EQ(out.error().args.at(0), "SpawnInstance");
}

TEST_F(FakeWmi, EventWithoutTargetInstance)
{
    auto s = session();
    ASSERT_TRUE(s);
    const auto job = s->wait_job("job");
    ASSERT_FALSE(job);
    EXPECT_EQ(job.error().args.at(0), "TargetInstance");
}
#endif
