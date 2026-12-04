// SPDX-License-Identifier: AGPL-3.0-or-later
#include "modules/builtin.hpp"
#include "service/daemon.hpp"

int main(int argc, char** argv)
{
    return wolng::service_main(argc, argv, wolng::builtin_modules());
}
