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

#include "modules/docker-common/http.hpp"

#include "core/text.hpp"

#include <charconv>

namespace wolng {

namespace {

using Result = std::optional<Expected<HttpResponse>>;

Result failure(std::string text)
{
    return Expected<HttpResponse>(make_error("err_http", {std::move(text)}));
}

// Dechunks the body; nullopt: more data needed.
std::optional<Expected<std::string>> dechunk(std::string_view data)
{
    std::string out;
    std::size_t pos = 0;
    for (;;) {
        const auto line_end = data.find("\r\n", pos);
        if (line_end == std::string_view::npos) {
            return std::nullopt;
        }
        auto size_text = trim(data.substr(pos, line_end - pos));
        size_text = size_text.substr(0, size_text.find(';'));
        std::size_t size = 0;
        const auto [end, ec] = std::from_chars(size_text.data(), size_text.data() + size_text.size(), size, 16);
        if (ec != std::errc() || end != size_text.data() + size_text.size() || size_text.empty() ||
            size > max_http_response) {
            return Expected<std::string>(make_error("err_http", {"bad chunk size"}));
        }
        if (size == 0) {
            return Expected<std::string>(std::move(out));
        }
        const auto chunk = line_end + 2;
        if (data.size() < chunk + size + 2) {
            return std::nullopt;
        }
        out.append(data.substr(chunk, size));
        pos = chunk + size + 2;
    }
}

} // namespace

std::string http_request(std::string_view method, std::string_view target, std::string_view body)
{
    std::string out = std::string(method) + " " + std::string(target) + " HTTP/1.1\r\nHost: docker\r\n";
    if (!body.empty()) {
        out += "Content-Type: application/json\r\n";
    }
    if (method == "POST" || !body.empty()) {
        out += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    }
    return out + "Connection: close\r\n\r\n" + std::string(body);
}

std::optional<Expected<HttpResponse>> parse_http_response(std::string_view data, bool eof)
{
    const auto head_end = data.find("\r\n\r\n");
    if (head_end == std::string_view::npos) {
        return eof ? failure("incomplete response") : Result{};
    }
    const auto lines = split(data.substr(0, head_end), '\n');
    const auto status_line = trim(lines.front());
    const auto status = status_line.size() >= 12 && starts_with(status_line, "HTTP/1.") && status_line[8] == ' '
                            ? parse_uint(status_line.substr(9, 3), 999)
                            : std::nullopt;
    if (!status || *status < 100) {
        return failure("bad status line");
    }
    std::optional<std::uint64_t> length;
    bool chunked = false;
    for (std::size_t i = 1; i < lines.size(); ++i) {
        const auto colon = lines[i].find(':');
        if (colon == std::string::npos) {
            return failure("bad header");
        }
        const auto name = to_lower(trim(std::string_view(lines[i]).substr(0, colon)));
        const auto value = trim(std::string_view(lines[i]).substr(colon + 1));
        if (name == "content-length") {
            length = parse_uint(value, max_http_response);
            if (!length) {
                return failure("bad content length");
            }
        } else if (name == "transfer-encoding") {
            chunked = to_lower(value).find("chunked") != std::string::npos;
        }
    }
    HttpResponse r;
    r.status = static_cast<int>(*status);
    const auto body = data.substr(head_end + 4);
    if (r.status == 204 || r.status == 304) {
        return Expected<HttpResponse>(std::move(r));
    }
    if (chunked) {
        auto decoded = dechunk(body);
        if (!decoded) {
            return eof ? failure("incomplete response") : Result{};
        }
        if (!*decoded) {
            return Expected<HttpResponse>(decoded->error());
        }
        r.body = std::move(**decoded);
    } else if (length) {
        if (body.size() < *length) {
            return eof ? failure("incomplete response") : Result{};
        }
        r.body = std::string(body.substr(0, *length));
    } else {
        if (!eof) {
            return std::nullopt;
        }
        r.body = std::string(body);
    }
    return Expected<HttpResponse>(std::move(r));
}

} // namespace wolng
