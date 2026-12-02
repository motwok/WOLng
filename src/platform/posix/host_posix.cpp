// SPDX-License-Identifier: AGPL-3.0-or-later
#include "platform/posix/host_posix.hpp"

#include "core/text.hpp"
#include "platform/posix/api.hpp"

#include <cerrno>

namespace wolng {

std::string shutdown_when(std::uint32_t delay_seconds)
{
    if (delay_seconds == 0) {
        return "now";
    }
    return "+" + std::to_string((delay_seconds + 59) / 60);
}

Status process_status(const std::string& program, const ProcessResult& r)
{
    if (r.start_error) {
        return *r.start_error;
    }
    if (r.timed_out) {
        return make_error("err_process_timeout", {program});
    }
    if (r.exit_code != 0) {
        return make_error("err_process_exit",
                          {program, std::to_string(r.exit_code), std::string(trim(r.err.empty() ? r.out : r.err))});
    }
    return ok_status();
}

LinuxHostControl::LinuxHostControl(ProcessRunner& runner, EventLoop& loop, std::string shutdown_program,
                                   std::string scheduled_marker)
    : runner_(runner), loop_(loop), program_(std::move(shutdown_program)), marker_(std::move(scheduled_marker))
{
}

void LinuxHostControl::schedule(Action action, std::uint32_t delay_seconds, const std::string& message,
                                std::function<void(Status)> done)
{
    const std::string mode = action == Action::restart ? "-r" : "-h";
    runner_.run({program_, mode, shutdown_when(delay_seconds), message}, std::chrono::seconds(30),
                [program = program_, done = std::move(done)](ProcessResult r) { done(process_status(program, r)); });
}

void LinuxHostControl::cancel(std::function<void(Expected<bool>)> done)
{
    struct stat st {};
    if (posix_api().lstat(marker_.c_str(), &st) != 0) {
        loop_.post([done = std::move(done)] { done(false); });
        return;
    }
    runner_.run({program_, "-c"}, std::chrono::seconds(30),
                [program = program_, done = std::move(done)](ProcessResult r) {
                    auto st = process_status(program, r);
                    if (!st) {
                        done(st.error());
                        return;
                    }
                    done(true);
                });
}

} // namespace wolng
