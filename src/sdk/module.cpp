// SPDX-License-Identifier: AGPL-3.0-or-later
#include "sdk/module.hpp"

#include <thread>

namespace wolng {

Outcome Outcome::unchanged(std::string state)
{
    Outcome o;
    o.kind = Kind::unchanged;
    o.state = std::move(state);
    return o;
}

Outcome Outcome::failed(Error error, std::string reason)
{
    Outcome o;
    o.kind = Kind::failed;
    o.error = std::move(error);
    o.reason = std::move(reason);
    return o;
}

Outcome Outcome::canceled()
{
    Outcome o;
    o.kind = Kind::canceled;
    return o;
}

void Module::handle(const Datagram&, const PacketParse&, Event) {}

namespace {

class ThreadWorker final : public Worker {
public:
    void start(std::function<void()> job) override { std::thread(std::move(job)).detach(); }
};

} // namespace

Worker& thread_worker()
{
    static ThreadWorker worker;
    return worker;
}

} // namespace wolng
