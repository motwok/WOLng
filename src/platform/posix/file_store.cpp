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

#include "platform/posix/file_store.hpp"

#include "core/secret.hpp"
#include "platform/posix/api.hpp"
#include "platform/posix/loop.hpp"

#include <cerrno>

namespace wolng {

namespace {

Error file_error(const char* what, const std::string& path, int error)
{
    return make_error("err_file", {what, path, errno_text(error)});
}

std::string directory_of(const std::string& path)
{
    const auto slash = path.rfind('/');
    return slash == std::string::npos ? std::string(".") : (slash == 0 ? std::string("/") : path.substr(0, slash));
}

Expected<IniParse> read_ini_file(const std::string& path)
{
    auto text = read_text_file(path);
    if (!text) {
        return text.error();
    }
    auto parsed = parse_ini(*text, path);
    secure_zero(text->data(), text->size());
    return parsed;
}

} // namespace

Expected<std::string> read_text_file(const std::string& path)
{
    auto& api = posix_api();
    const int fd = api.open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        if (errno == ENOENT) {
            return std::string();
        }
        return file_error("open", path, errno);
    }
    std::string text;
    char buffer[4096];
    for (;;) {
        const auto n = api.read(fd, buffer, sizeof buffer);
        if (n == 0) {
            break;
        }
        if (n < 0) {
            const int error = errno;
            api.close(fd);
            return file_error("read", path, error);
        }
        text.append(buffer, static_cast<std::size_t>(n));
    }
    secure_zero(buffer, sizeof buffer);
    api.close(fd);
    return text;
}

Status write_file_atomic(const std::string& path, const std::string& content, mode_t mode)
{
    auto& api = posix_api();
    const auto slash = path.rfind('/');
    const std::string tmp = path.substr(0, slash + 1) + "." + path.substr(slash + 1) + ".tmp";
    api.unlink(tmp.c_str());
    const int fd = api.open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, mode);
    if (fd < 0) {
        return file_error("open", tmp, errno);
    }
    std::size_t done = 0;
    while (done < content.size()) {
        const auto n = api.write(fd, content.data() + done, content.size() - done);
        if (n < 0) {
            const int error = errno;
            api.close(fd);
            api.unlink(tmp.c_str());
            return file_error("write", tmp, error);
        }
        done += static_cast<std::size_t>(n);
    }
    if (api.fsync(fd) != 0) {
        const int error = errno;
        api.close(fd);
        api.unlink(tmp.c_str());
        return file_error("fsync", tmp, error);
    }
    api.close(fd);
    if (api.rename(tmp.c_str(), path.c_str()) != 0) {
        const int error = errno;
        api.unlink(tmp.c_str());
        return file_error("rename", path, error);
    }
    return ok_status();
}

FileStore::FileStore(std::string directory, std::string config_file, uid_t trusted_owner)
    : directory_(std::move(directory)), trusted_owner_(trusted_owner)
{
    const std::string base = directory_ + "/" + std::string(daemon_name);
    config_path_ = config_file.empty() ? base + ".conf" : std::move(config_file);
    targets_path_ = base + ".targets";
    keys_path_ = directory_ + "/keys";
    secrets_path_ = directory_ + "/secrets";
}

std::string FileStore::describe() const
{
    return config_path_;
}

Status FileStore::check_path(const std::string& path, bool directory, bool secret)
{
    struct stat st{};
    if (posix_api().lstat(path.c_str(), &st) != 0) {
        if (errno == ENOENT) {
            return ok_status();
        }
        return file_error("lstat", path, errno);
    }
    const bool right_type = directory ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode);
    const mode_t forbidden = secret ? 077 : 022;
    if (!right_type || st.st_uid != trusted_owner_ || (st.st_mode & forbidden) != 0) {
        return make_error("err_not_trusted", {path});
    }
    return ok_status();
}

Status FileStore::check_trust()
{
    for (const auto& [path, directory, secret] :
         {std::tuple{directory_, true, false}, std::tuple{config_path_, false, false},
          std::tuple{targets_path_, false, true}, std::tuple{keys_path_, false, true},
          std::tuple{secrets_path_, false, true}}) {
        auto st = check_path(path, directory, secret);
        if (!st) {
            return st;
        }
    }
    return ok_status();
}

Status FileStore::ensure_directory()
{
    if (posix_api().mkdir(directory_.c_str(), 0700) != 0 && errno != EEXIST) {
        return file_error("mkdir", directory_, errno);
    }
    return ok_status();
}

Expected<IniParse> FileStore::read_config()
{
    return read_ini_file(config_path_);
}

Status FileStore::set_config(const SectionInfo& section, const std::string& arg, const KeyInfo&,
                             const std::string& name, const std::vector<std::string>& values)
{
    auto st = ensure_directory();
    if (!st) {
        return st;
    }
    auto text = read_text_file(config_path_);
    if (!text) {
        return text.error();
    }
    const auto arg_kind = section.arg;
    const auto updated = ini_set(*text, section.name, arg, name, values, [arg_kind](auto a, auto b) {
        return canonical_arg(arg_kind, a) == canonical_arg(arg_kind, b);
    });
    return write_file_atomic(config_path_, updated, 0600);
}

Expected<IniParse> FileStore::read_targets()
{
    return read_ini_file(targets_path_);
}

Status FileStore::write_targets(const TargetMap& targets)
{
    auto st = ensure_directory();
    if (!st) {
        return st;
    }
    return write_file_atomic(targets_path_, write_ini(targets_document(targets)), 0600);
}

Expected<IniParse> FileStore::read_keys()
{
    return read_ini_file(keys_path_);
}

Status FileStore::write_keys(const KeyMap& keys)
{
    auto st = ensure_directory();
    if (!st) {
        return st;
    }
    auto doc = keys_document(keys);
    auto text = write_ini(doc);
    wipe(doc);
    st = write_file_atomic(keys_path_, text, 0600);
    secure_zero(text.data(), text.size());
    return st;
}

Expected<IniParse> FileStore::read_secrets()
{
    return read_ini_file(secrets_path_);
}

Status FileStore::write_secrets(const SecretMap& secrets)
{
    auto st = ensure_directory();
    if (!st) {
        return st;
    }
    auto doc = secrets_document(secrets);
    auto text = write_ini(doc);
    wipe(doc);
    st = write_file_atomic(secrets_path_, text, 0600);
    secure_zero(text.data(), text.size());
    return st;
}

Status FileStore::watch(EventLoop& loop, std::function<void()> on_change)
{
    auto st = ensure_directory();
    if (!st) {
        return st;
    }
    auto& posix_loop = static_cast<PosixLoop&>(loop);
    st = posix_loop.watch_directory(directory_, on_change);
    const auto config_dir = directory_of(config_path_);
    if (st && config_dir != directory_) {
        st = posix_loop.watch_directory(config_dir, on_change);
    }
    return st;
}

} // namespace wolng
