// SPDX-License-Identifier: AGPL-3.0-or-later
#include "platform/posix/module_loader.hpp"

#include "platform/posix/api.hpp"

#include <algorithm>
#include <cerrno>

namespace wolng {

PosixModuleLoader::PosixModuleLoader(std::string directory, uid_t trusted_owner, std::string prefix, std::string suffix)
    : directory_(std::move(directory)), trusted_owner_(trusted_owner), prefix_(std::move(prefix)),
      suffix_(std::move(suffix))
{
}

Status PosixModuleLoader::check_trust(const std::string& path)
{
    struct stat st{};
    if (posix_api().lstat(path.c_str(), &st) != 0) {
        if (errno == ENOENT) {
            return ok_status();
        }
        return make_error("err_file", {"lstat", path, errno_text(errno)});
    }
    const bool owner = st.st_uid == 0 || st.st_uid == trusted_owner_;
    if ((!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode)) || !owner || (st.st_mode & 022) != 0) {
        return make_error("err_not_trusted", {path});
    }
    return ok_status();
}

Expected<std::vector<std::string>> PosixModuleLoader::files()
{
    auto& api = posix_api();
    std::vector<std::string> out;
    DIR* dir = api.opendir(directory_.c_str());
    if (dir == nullptr) {
        if (errno == ENOENT) {
            return out;
        }
        return make_error("err_file", {"opendir", directory_, errno_text(errno)});
    }
    while (const dirent* entry = api.readdir(dir)) {
        const std::string name = entry->d_name;
        if (name.size() > prefix_.size() + suffix_.size() && name.starts_with(prefix_) && name.ends_with(suffix_)) {
            out.push_back(directory_ + "/" + name);
        }
    }
    api.closedir(dir);
    std::sort(out.begin(), out.end());
    return out;
}

Expected<ModuleLoader::Entry> PosixModuleLoader::load(const std::string& path)
{
    auto& api = posix_api();
    void* handle = api.dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (handle == nullptr) {
        const char* text = dlerror();
        return make_error("err_module_load", {path, text != nullptr ? text : "?"});
    }
    void* symbol = api.dlsym(handle, "wolng_module_entry");
    if (symbol == nullptr) {
        dlclose(handle);
        return make_error("err_module_entry", {path});
    }
    return reinterpret_cast<Entry>(symbol);
}

} // namespace wolng
