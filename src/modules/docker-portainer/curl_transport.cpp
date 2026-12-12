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

// HTTPS over libcurl (PORT-1); Linux and macOS the system library, Windows vcpkg with Schannel.
#include "modules/docker-portainer/portainer_backend.hpp"

#include <curl/curl.h>

namespace wolng {

namespace {

constexpr std::size_t max_body = 16 * 1024 * 1024;

std::size_t collect(char* data, std::size_t size, std::size_t count, void* user)
{
    auto& out = *static_cast<std::string*>(user);
    const auto n = size * count;
    if (out.size() + n > max_body) {
        return 0;
    }
    out.append(data, n);
    return n;
}

class CurlTransport final : public PortainerTransport {
public:
    CurlTransport(std::string base_url, Secret api_key, bool verify_tls, std::chrono::seconds timeout)
        : base_url_(std::move(base_url)), api_key_(std::move(api_key)), verify_tls_(verify_tls), timeout_(timeout)
    {
        static const bool initialized = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
        static_cast<void>(initialized);
    }

    Expected<PortainerResponse> request(std::string_view method, const std::string& path,
                                        const std::string& body) override
    {
        const auto url = base_url_ + path;
        CURL* curl = curl_easy_init();
        std::string header(api_key_.bytes().begin(), api_key_.bytes().end());
        header.insert(0, "X-API-Key: ");
        curl_slist* headers = nullptr;
        if (!api_key_.empty()) {
            headers = curl_slist_append(headers, header.c_str());
        }
        secure_zero(header.data(), header.size());
        if (!body.empty()) {
            headers = curl_slist_append(headers, "Content-Type: application/json");
        }
        const std::string verb(method);
        PortainerResponse r;
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, verb.c_str());
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        if (!body.empty() || verb != "GET") {
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(body.size()));
        }
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collect);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &r.body);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, static_cast<long>(timeout_.count()));
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, verify_tls_ ? 1L : 0L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, verify_tls_ ? 2L : 0L);
#if defined(_WIN32)
        // The Windows certificate store (PORT-1).
        curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, static_cast<long>(CURLSSLOPT_NATIVE_CA));
#endif
        const auto code = curl_easy_perform(curl);
        long status = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        curl_slist_free_all(headers);
        curl_easy_cleanup(curl);
        if (code != CURLE_OK) {
            return make_error("err_portainer_connect", {url, curl_easy_strerror(code)});
        }
        r.status = static_cast<int>(status);
        return r;
    }

private:
    std::string base_url_;
    Secret api_key_;
    bool verify_tls_;
    std::chrono::seconds timeout_;
};

} // namespace

std::shared_ptr<PortainerTransport> make_curl_transport(std::string base_url, Secret api_key, bool verify_tls,
                                                        std::chrono::seconds timeout)
{
    while (!base_url.empty() && base_url.back() == '/') {
        base_url.pop_back();
    }
    return std::make_shared<CurlTransport>(std::move(base_url), std::move(api_key), verify_tls, timeout);
}

} // namespace wolng
