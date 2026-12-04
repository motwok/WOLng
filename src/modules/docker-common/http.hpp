// SPDX-License-Identifier: AGPL-3.0-or-later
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

// One request per connection; POST without a body (DK-1).
std::string http_request(std::string_view method, std::string_view target);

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
