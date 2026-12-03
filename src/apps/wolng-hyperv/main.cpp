// SPDX-License-Identifier: AGPL-3.0-or-later
#include "hyperv/hyperv_backend.hpp"

int main(int argc, char** argv)
{
    return wolng::machine_service_main(wolng::ProgramKind::hyperv, argc, argv, wolng::hyperv_platforms);
}
