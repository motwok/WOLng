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

#include "modules/docker-common/transport.hpp"
#include "platform/windows/api.hpp"

namespace wolng {

namespace {

class PipeTransport final : public DockerTransport {
public:
    explicit PipeTransport(std::string path) : path_(std::move(path)), wide_(to_wide(path_)) {}

    Expected<HttpResponse> request(std::string_view method, const std::string& target, const std::string& body) override
    {
        auto& api = win_api();
        HANDLE pipe =
            api.CreateFileW(wide_.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (pipe == INVALID_HANDLE_VALUE && GetLastError() == ERROR_PIPE_BUSY &&
            api.WaitNamedPipeW(wide_.c_str(), 5000)) {
            pipe = api.CreateFileW(wide_.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        }
        if (pipe == INVALID_HANDLE_VALUE) {
            return failed(GetLastError());
        }
        auto result = exchange(pipe, http_request(method, target, body));
        CloseHandle(pipe);
        return result;
    }

private:
    Error failed(DWORD error) const { return make_error("err_docker_connect", {path_, win_error_text(error)}); }

    Expected<HttpResponse> exchange(HANDLE pipe, const std::string& request) const
    {
        auto& api = win_api();
        DWORD written = 0;
        if (!api.WriteFile(pipe, request.data(), static_cast<DWORD>(request.size()), &written, nullptr)) {
            return failed(GetLastError());
        }
        return read_http_response([&](char* buffer, std::size_t size) -> Expected<std::size_t> {
            DWORD n = 0;
            if (api.ReadFile(pipe, buffer, static_cast<DWORD>(size), &n, nullptr)) {
                return static_cast<std::size_t>(n);
            }
            const DWORD error = GetLastError();
            if (error == ERROR_BROKEN_PIPE || error == ERROR_PIPE_NOT_CONNECTED) {
                return std::size_t{0};
            }
            if (error == ERROR_MORE_DATA) {
                return static_cast<std::size_t>(n);
            }
            return failed(error);
        });
    }

    std::string path_;
    std::wstring wide_;
};

} // namespace

std::shared_ptr<DockerTransport> make_docker_transport(const std::string& socket)
{
    return std::make_shared<PipeTransport>(socket);
}

} // namespace wolng
