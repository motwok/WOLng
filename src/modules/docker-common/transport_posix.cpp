// SPDX-License-Identifier: AGPL-3.0-or-later
#include "modules/docker-common/transport.hpp"
#include "platform/posix/api.hpp"

#include <sys/un.h>

#include <cerrno>
#include <cstring>

namespace wolng {

namespace {

#if defined(__APPLE__)
constexpr int send_flags = 0;
#else
constexpr int send_flags = MSG_NOSIGNAL;
#endif

class UnixTransport final : public DockerTransport {
public:
    explicit UnixTransport(std::string path) : path_(std::move(path)) {}

    Expected<HttpResponse> request(std::string_view method, const std::string& target, const std::string& body) override
    {
        auto& api = posix_api();
        sockaddr_un addr{};
        if (path_.size() >= sizeof addr.sun_path) {
            return failed(ENAMETOOLONG);
        }
        addr.sun_family = AF_UNIX;
        std::memcpy(addr.sun_path, path_.c_str(), path_.size() + 1);
        const int fd = api.socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0) {
            return failed(errno);
        }
        api.fcntl(fd, F_SETFD, FD_CLOEXEC);
#if defined(__APPLE__)
        const int on = 1;
        api.setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
        auto result = exchange(fd, addr, http_request(method, target, body));
        api.close(fd);
        return result;
    }

private:
    Error failed(int error) const { return make_error("err_docker_connect", {path_, errno_text(error)}); }

    Expected<HttpResponse> exchange(int fd, const sockaddr_un& addr, const std::string& request) const
    {
        auto& api = posix_api();
        if (api.connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) != 0) {
            return failed(errno);
        }
        for (std::size_t sent = 0; sent < request.size();) {
            const auto n = api.sendto(fd, request.data() + sent, request.size() - sent, send_flags, nullptr, 0);
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return failed(errno);
            }
            sent += static_cast<std::size_t>(n);
        }
        return read_http_response([&](char* buffer, std::size_t size) -> Expected<std::size_t> {
            for (;;) {
                const auto n = api.read(fd, buffer, size);
                if (n >= 0) {
                    return static_cast<std::size_t>(n);
                }
                if (errno != EINTR) {
                    return failed(errno);
                }
            }
        });
    }

    std::string path_;
};

} // namespace

std::shared_ptr<DockerTransport> make_docker_transport(const std::string& socket)
{
    return std::make_shared<UnixTransport>(socket);
}

} // namespace wolng
