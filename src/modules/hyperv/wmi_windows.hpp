// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "modules/hyperv/hyperv_backend.hpp"
#include "platform/windows/api.hpp"

#include <oaidl.h>

namespace wolng {

// A WMI property as WmiValue; integer arrays become lists, other arrays and types monostate.
WmiValue wmi_value(const VARIANT& v);

} // namespace wolng
