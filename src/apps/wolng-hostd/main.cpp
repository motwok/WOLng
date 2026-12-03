// SPDX-License-Identifier: AGPL-3.0-or-later
#include "service/daemon.hpp"

int main(int argc, char** argv)
{
    return wolng::service_main(wolng::ProgramKind::hostd, argc, argv);
}
