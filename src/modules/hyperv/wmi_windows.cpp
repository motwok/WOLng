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

#include "modules/hyperv/wmi_windows.hpp"

#include <wbemidl.h>
#include <wrl/client.h>

#include <cstdio>
#include <mutex>

namespace wolng {

namespace {

using Microsoft::WRL::ComPtr;

std::string hresult_text(HRESULT hr)
{
    char buffer[16];
    std::snprintf(buffer, sizeof buffer, "0x%08lX", static_cast<unsigned long>(hr));
    return buffer;
}

Error wmi_error(const char* what, HRESULT hr)
{
    return make_error("err_wmi", {what, hresult_text(hr)});
}

class Bstr {
public:
    explicit Bstr(const std::string& text) : value_(SysAllocString(to_wide(text).c_str())) {}
    Bstr(const Bstr&) = delete;
    Bstr& operator=(const Bstr&) = delete;
    ~Bstr() { SysFreeString(value_); }
    BSTR get() const { return value_; }

private:
    BSTR value_;
};

class Variant {
public:
    Variant() { VariantInit(&v); }
    Variant(const Variant&) = delete;
    Variant& operator=(const Variant&) = delete;
    ~Variant() { VariantClear(&v); }
    VARIANT v;
};

WmiValue to_list(const VARIANT& v)
{
    SAFEARRAY* array = v.parray;
    LONG low = 0;
    LONG high = -1;
    if (array == nullptr || SafeArrayGetDim(array) != 1 || FAILED(SafeArrayGetLBound(array, 1, &low)) ||
        FAILED(SafeArrayGetUBound(array, 1, &high))) {
        return std::monostate{};
    }
    std::vector<std::int64_t> out;
    for (LONG i = low; i <= high; ++i) {
        Variant item;
        item.v.vt = static_cast<VARTYPE>(v.vt & ~VT_ARRAY);
        if (FAILED(SafeArrayGetElement(array, &i, &item.v.llVal))) {
            item.v.vt = VT_EMPTY;
            return std::monostate{};
        }
        out.push_back(std::get<std::int64_t>(wmi_value(item.v)));
    }
    return out;
}

} // namespace

WmiValue wmi_value(const VARIANT& v)
{
    if ((v.vt & VT_ARRAY) != 0) {
        const auto base = v.vt & ~VT_ARRAY;
        const bool integer = base == VT_I1 || base == VT_I2 || base == VT_I4 || base == VT_I8 || base == VT_UI1 ||
                             base == VT_UI2 || base == VT_UI4 || base == VT_UI8 || base == VT_INT || base == VT_UINT;
        return integer ? to_list(v) : WmiValue{std::monostate{}};
    }
    switch (v.vt) {
    case VT_BSTR:
        return to_utf8(v.bstrVal);
    case VT_BOOL:
        return v.boolVal != VARIANT_FALSE;
    case VT_I1:
    case VT_I2:
    case VT_I4:
    case VT_I8:
    case VT_UI1:
    case VT_UI2:
    case VT_UI4:
    case VT_UI8:
    case VT_INT:
    case VT_UINT: {
        // Cannot fail between integer types.
        Variant converted;
        VariantChangeType(&converted.v, &v, 0, VT_I8);
        return static_cast<std::int64_t>(converted.v.llVal);
    }
    default:
        return std::monostate{};
    }
}

namespace {

Expected<WmiObject> to_object(IWbemClassObject* object)
{
    WmiObject out;
    Variant path;
    if (SUCCEEDED(object->Get(L"__PATH", 0, &path.v, nullptr, nullptr)) && path.v.vt == VT_BSTR) {
        out.path = to_utf8(path.v.bstrVal);
    }
    HRESULT hr = object->BeginEnumeration(WBEM_FLAG_NONSYSTEM_ONLY);
    if (FAILED(hr)) {
        return wmi_error("BeginEnumeration", hr);
    }
    for (;;) {
        BSTR name = nullptr;
        Variant value;
        hr = object->Next(0, &name, &value.v, nullptr, nullptr);
        if (hr != WBEM_S_NO_ERROR) {
            break;
        }
        out.props[to_utf8(name)] = wmi_value(value.v);
        SysFreeString(name);
    }
    object->EndEnumeration();
    return out;
}

class ComSession final : public WmiSession {
public:
    Status open()
    {
        const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        uninit_ = SUCCEEDED(init);
        static std::once_flag security;
        std::call_once(security, [] {
            CoInitializeSecurity(nullptr, -1, nullptr, nullptr, RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE,
                                 nullptr, EOAC_NONE, nullptr);
        });
        ComPtr<IWbemLocator> locator;
        HRESULT hr =
            win_api().CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&locator));
        if (FAILED(hr)) {
            return wmi_error("CoCreateInstance", hr);
        }
        Bstr ns("ROOT\\virtualization\\v2");
        hr = locator->ConnectServer(ns.get(), nullptr, nullptr, nullptr, 0, nullptr, nullptr, &services_);
        if (hr == WBEM_E_INVALID_NAMESPACE) {
            return make_error("err_hyperv_missing");
        }
        if (FAILED(hr)) {
            return wmi_error("ConnectServer", hr);
        }
        hr = CoSetProxyBlanket(services_.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                               RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
        if (FAILED(hr)) {
            return wmi_error("CoSetProxyBlanket", hr);
        }
        return ok_status();
    }

    ~ComSession() override
    {
        services_.Reset();
        if (uninit_) {
            CoUninitialize();
        }
    }

    Expected<std::vector<WmiObject>> query(const std::string& wql) override
    {
        ComPtr<IEnumWbemClassObject> found;
        Bstr language("WQL");
        Bstr text(wql);
        HRESULT hr = services_->ExecQuery(language.get(), text.get(),
                                          WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &found);
        if (FAILED(hr)) {
            return wmi_error("ExecQuery", hr);
        }
        std::vector<WmiObject> out;
        for (;;) {
            ComPtr<IWbemClassObject> object;
            ULONG count = 0;
            hr = found->Next(static_cast<long>(WBEM_INFINITE), 1, &object, &count);
            if (FAILED(hr)) {
                return wmi_error("ExecQuery", hr);
            }
            if (count == 0) {
                return out;
            }
            auto o = to_object(object.Get());
            if (!o) {
                return o.error();
            }
            out.push_back(std::move(*o));
        }
    }

    Expected<WmiObject> call(const std::string& path, const std::string& method, const WmiArgs& in) override
    {
        // __PATH: \\HOST\root\virtualization\v2:<Class>.<Key>=...
        const auto colon = path.find(':');
        const auto cls = path.substr(colon + 1, path.find('.', colon) - colon - 1);
        ComPtr<IWbemClassObject> definition;
        Bstr class_name(cls);
        HRESULT hr = services_->GetObject(class_name.get(), 0, nullptr, &definition, nullptr);
        if (FAILED(hr)) {
            return wmi_error("GetObject", hr);
        }
        ComPtr<IWbemClassObject> in_definition;
        const auto wide_method = to_wide(method);
        hr = definition->GetMethod(wide_method.c_str(), 0, &in_definition, nullptr);
        if (FAILED(hr) || !in_definition) {
            return wmi_error("GetMethod", hr);
        }
        ComPtr<IWbemClassObject> params;
        hr = in_definition->SpawnInstance(0, &params);
        if (FAILED(hr)) {
            return wmi_error("SpawnInstance", hr);
        }
        for (const auto& [name, value] : in) {
            Variant v;
            if (const auto* s = std::get_if<std::string>(&value)) {
                v.v.vt = VT_BSTR;
                v.v.bstrVal = SysAllocString(to_wide(*s).c_str());
            } else if (const auto* b = std::get_if<bool>(&value)) {
                v.v.vt = VT_BOOL;
                v.v.boolVal = *b ? VARIANT_TRUE : VARIANT_FALSE;
            } else {
                v.v.vt = VT_I4;
                v.v.lVal = static_cast<LONG>(std::get<std::int64_t>(value));
            }
            hr = params->Put(to_wide(name).c_str(), 0, &v.v, 0);
            if (FAILED(hr)) {
                return wmi_error("Put", hr);
            }
        }
        ComPtr<IWbemClassObject> out;
        Bstr object_path(path);
        Bstr method_name(method);
        hr = services_->ExecMethod(object_path.get(), method_name.get(), 0, nullptr, params.Get(), &out, nullptr);
        // A missing instance gives success without out parameters.
        if (FAILED(hr) || !out) {
            return wmi_error("ExecMethod", hr);
        }
        return to_object(out.Get());
    }

    Expected<WmiObject> wait_job(const std::string& path) override
    {
        auto job = get(path);
        if (!job) {
            return job;
        }
        // Subscribe first, then read the job again: an end between both is not missed (HV-5, E-31).
        ComPtr<IEnumWbemClassObject> events;
        Bstr language("WQL");
        Bstr text("SELECT * FROM __InstanceModificationEvent WITHIN 1 WHERE TargetInstance ISA 'Msvm_ConcreteJob' "
                  "AND TargetInstance.InstanceID = '" +
                  job->text("InstanceID") + "'");
        HRESULT hr = services_->ExecNotificationQuery(
            language.get(), text.get(), WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &events);
        if (FAILED(hr)) {
            return wmi_error("ExecNotificationQuery", hr);
        }
        job = get(path);
        while (job && job->number("JobState").value_or(0) < 7) {
            ComPtr<IWbemClassObject> event;
            ULONG count = 0;
            hr = events->Next(static_cast<long>(WBEM_INFINITE), 1, &event, &count);
            if (FAILED(hr) || count == 0) {
                return wmi_error("ExecNotificationQuery", hr);
            }
            Variant target;
            hr = event->Get(L"TargetInstance", 0, &target.v, nullptr, nullptr);
            if (FAILED(hr) || target.v.vt != VT_UNKNOWN) {
                return wmi_error("TargetInstance", hr);
            }
            ComPtr<IWbemClassObject> instance;
            target.v.punkVal->QueryInterface(IID_PPV_ARGS(&instance));
            job = to_object(instance.Get());
        }
        return job;
    }

private:
    Expected<WmiObject> get(const std::string& path)
    {
        ComPtr<IWbemClassObject> object;
        Bstr object_path(path);
        const HRESULT hr = services_->GetObject(object_path.get(), 0, nullptr, &object, nullptr);
        if (FAILED(hr)) {
            return wmi_error("GetObject", hr);
        }
        return to_object(object.Get());
    }

    bool uninit_ = false;
    ComPtr<IWbemServices> services_;
};

} // namespace

Expected<std::unique_ptr<WmiSession>> connect_wmi()
{
    auto session = std::make_unique<ComSession>();
    auto st = session->open();
    if (!st) {
        return st.error();
    }
    return std::unique_ptr<WmiSession>(std::move(session));
}

} // namespace wolng
