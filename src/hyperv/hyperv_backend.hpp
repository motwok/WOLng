// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "machines/platforms.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace wolng {

using WmiValue = std::variant<std::monostate, std::string, std::int64_t, bool, std::vector<std::int64_t>>;

// A WMI instance: __PATH and its non-system properties.
struct WmiObject {
    std::string path;
    std::map<std::string, WmiValue> props;

    std::string text(const std::string& name) const;
    // An integer array yields its first element.
    std::optional<std::int64_t> number(const std::string& name) const;
};

using WmiArgs = std::vector<std::pair<std::string, WmiValue>>;

// root\virtualization\v2 of one worker thread (HV-1); tests use a fake.
class WmiSession {
public:
    virtual ~WmiSession() = default;
    virtual Expected<std::vector<WmiObject>> query(const std::string& wql) = 0;
    // Executes a method of the instance at path; returns the out parameters.
    virtual Expected<WmiObject> call(const std::string& path, const std::string& method, const WmiArgs& in) = 0;
    // Waits until the job at path has ended (JobState >= 7) and returns it (HV-5).
    virtual Expected<WmiObject> wait_job(const std::string& path) = 0;
};

using WmiConnect = std::function<Expected<std::unique_ptr<WmiSession>>()>;

// EnabledState as text (HV-4).
std::string hyperv_state_name(std::int64_t state);

// Hyper-V over WMI (spec 12); every call opens its own session in the calling worker thread.
class HyperVBackend final : public NativeBackend {
public:
    explicit HyperVBackend(WmiConnect connect);

    Expected<std::vector<Machine>> list() override;
    Outcome perform(const Machine& machine, Action action) override;
    Expected<std::string> state(const Machine& machine) override;

private:
    Expected<WmiObject> computer_system(WmiSession& session, const std::string& id);
    Outcome finish(WmiSession& session, const std::string& method, const Expected<WmiObject>& out);

    WmiConnect connect_;
};

#if defined(_WIN32)
// COM adapter: COM in the MTA, root\virtualization\v2 (HV-1).
Expected<std::unique_ptr<WmiSession>> connect_wmi();

// connect_wmi for members of Administrators or Hyper-V Administrators only (HV-10).
Expected<std::unique_ptr<WmiSession>> connect_hyperv();

// The hyperv platform unless switched off (MACH-1, HV-8).
PlatformList hyperv_platforms(const ServiceConfig& config, const PlatformDeps& deps);
#endif

} // namespace wolng
