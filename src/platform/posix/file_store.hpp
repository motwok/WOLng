// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "platform/platform.hpp"

#include <sys/types.h>

#include <string>

namespace wolng {

// Directory store of Linux and macOS (CFG-1, KEY-2, KEY-6): wolngd.conf, wolngd.targets, keys, secrets.
class FileStore final : public ServiceStore {
public:
    FileStore(std::string directory, std::string config_file, uid_t trusted_owner);

    std::string describe() const override;
    Status check_trust() override;
    Expected<IniParse> read_config() override;
    Status set_config(const SectionInfo& section, const std::string& arg, const KeyInfo& key, const std::string& name,
                      const std::vector<std::string>& values) override;
    Expected<IniParse> read_targets() override;
    Status write_targets(const TargetMap& targets) override;
    Expected<IniParse> read_keys() override;
    Status write_keys(const KeyMap& keys) override;
    Expected<IniParse> read_secrets() override;
    Status write_secrets(const SecretMap& secrets) override;
    Status watch(EventLoop& loop, std::function<void()> on_change) override;

    const std::string& config_path() const { return config_path_; }
    const std::string& targets_path() const { return targets_path_; }
    const std::string& keys_path() const { return keys_path_; }
    const std::string& secrets_path() const { return secrets_path_; }

private:
    Status ensure_directory();
    Status check_path(const std::string& path, bool directory, bool secret);

    std::string directory_;
    std::string config_path_;
    std::string targets_path_;
    std::string keys_path_;
    std::string secrets_path_;
    uid_t trusted_owner_;
};

// Reads a whole file; a missing file is an empty string.
Expected<std::string> read_text_file(const std::string& path);

// Temporary file, fsync, rename (CFG-4); mode of the new file.
Status write_file_atomic(const std::string& path, const std::string& content, mode_t mode);

} // namespace wolng
