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

#pragma once

#include "core/mac.hpp"
#include "core/secret.hpp"
#include "sdk/machines.hpp"

#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace wolng {

struct PortainerResponse {
    int status = 0;
    std::string body;
};

// HTTPS to [portainer] url with the API key (PORT-1, PORT-2). Blocking.
class PortainerTransport {
public:
    virtual ~PortainerTransport() = default;
    // path: from /api on; body: JSON, empty for none.
    virtual Expected<PortainerResponse> request(std::string_view method, const std::string& path,
                                                const std::string& body = {}) = 0;
};

// libcurl; base_url without a trailing slash. An empty key sends no X-API-Key header.
std::shared_ptr<PortainerTransport> make_curl_transport(std::string base_url, Secret api_key, bool verify_tls,
                                                        std::chrono::seconds timeout);

struct PortainerStack {
    int id = 0;
    int endpoint = 0;
    std::string name;
    int status = 0;   // 1 running, 2 stopped
    bool git = false; // GitConfig set
    std::string env;  // Env as JSON
};

// Version 2.19 or later (PORT-1); nullopt: no version in the answer.
std::optional<bool> portainer_version_ok(std::string_view version);

// Compose stacks (Type 2) of GET /api/stacks (PORT-3).
Expected<std::vector<PortainerStack>> parse_stacks(std::string_view json);

// MACs of de.mo2000.wolng.stack.mac in services.*.labels, map or list (PORT-3).
Expected<std::vector<Mac>> stack_file_macs(std::string_view yaml);

// The error of an answer that is not 2xx: message, else the status.
Error portainer_error(const PortainerResponse& r);

class PortainerBackend final : public NativeBackend {
public:
    // key_name: the secret, for the error when it is missing (transport null).
    PortainerBackend(std::shared_ptr<PortainerTransport> transport, std::string key_name);

    Expected<std::vector<Machine>> list() override;
    Outcome perform(const Machine& machine, Action action) override;
    Expected<std::string> state(const Machine& machine) override;
    // No kill and no hard reset of a stack (PORT-4).
    bool supports(const Machine& machine, Action action) const override;

private:
    Expected<PortainerResponse> call(std::string_view method, const std::string& path, const std::string& body = {});
    Expected<std::vector<PortainerStack>> stacks();
    Expected<PortainerStack> find(const Machine& machine);

    std::shared_ptr<PortainerTransport> transport_;
    std::string key_name_;
    std::mutex mutex_;
    std::map<std::string, PortainerStack> known_; // by machine ID
};

} // namespace wolng
