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
