// SPDX-License-Identifier: AGPL-3.0-or-later
#include "relay/relay.hpp"
#include "service/daemon.hpp"

int main(int argc, char** argv)
{
    return wolng::service_main(wolng::ProgramKind::relay, argc, argv,
                               [](wolng::EventLoop& loop, wolng::ProcessRunner&, wolng::Logger&,
                                  const wolng::Translator* translator) {
                                   return std::make_unique<wolng::Relay>(loop, wolng::make_udp_sender(),
                                                                         wolng::resolve_host, wolng::system_clock(),
                                                                         translator);
                               });
}
