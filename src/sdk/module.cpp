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

#include "core/text.hpp"

#include <algorithm>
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

bool names_target(const Target& target, std::string_view input)
{
    const auto mac = parse_mac(input);
    const auto colon = input.find(':');
    const auto own = target.id.find(':');
    const std::string_view id = target.id;
    const auto prefix = own == std::string::npos ? std::string_view() : id.substr(0, own);
    const auto rest = own == std::string::npos ? id : id.substr(own + 1);
    const bool prefixed = colon != std::string_view::npos && !prefix.empty() && input.substr(0, colon) == prefix;
    const auto wanted = prefixed ? input.substr(colon + 1) : input;
    const bool by_mac =
        !prefixed && mac && std::find(target.macs.begin(), target.macs.end(), *mac) != target.macs.end();
    return target.name == wanted || iequals(rest, wanted) || iequals(id, wanted) || by_mac;
}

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
