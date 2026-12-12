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

#include "core/expected.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace wolng {

// Largest response the client accepts (DK-1).
constexpr std::size_t max_http_response = 16 * 1024 * 1024;

struct HttpResponse {
    int status = 0;
    std::string body;
};

std::string http_request(std::string_view method, std::string_view target, std::string_view body = {});

// Parses the bytes received so far. nullopt: incomplete; eof: the peer closed the connection.
std::optional<Expected<HttpResponse>> parse_http_response(std::string_view data, bool eof);

// Reads chunks until the response is complete (DK-1). read returns the bytes read, 0 at the end, or an error.
template <class Read> Expected<HttpResponse> read_http_response(Read&& read)
{
    std::string data;
    char buffer[16384];
    for (;;) {
        Expected<std::size_t> n = read(buffer, sizeof buffer);
        if (!n) {
            return n.error();
        }
        data.append(buffer, *n);
        if (data.size() > max_http_response) {
            return make_error("err_http", {"response too large"});
        }
        if (auto r = parse_http_response(data, *n == 0)) {
            return std::move(*r);
        }
    }
}

} // namespace wolng
