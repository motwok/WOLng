// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "sdk/module.hpp"

#include <functional>
#include <memory>
#include <set>
#include <string>

namespace wolng {

// The module host: shutdown and restart of this computer through the OS (spec 11).
class HostModule final : public Module {
public:
    HostModule(ModuleHost& host, HostControl& control, std::function<std::string()> host_name);
    HostModule(ModuleHost& host, std::unique_ptr<HostControl> control, std::function<std::string()> host_name);

    const std::string& name() const override { return name_; }
    bool own_delay() const override { return true; }
    void configure(const ServiceConfig& config) override;
    std::optional<Claim> claims(const Mac& mac) override;
    void ask(const Mac& mac, std::function<void(std::optional<Claim>)> done) override;
    bool supports(const Target& target, Action action, bool with_totp) const override;
    void perform(const Target& target, const Mac& mac, const Request& request,
                 std::function<void(Outcome)> done) override;
    void list(std::function<void(Expected<std::vector<Target>>)> done) override;
    void state(const Target& target, std::function<void(Expected<std::string>)> done) override;

    // HOST-1: [host] mac, else the hardware MACs of the interfaces, as they are now.
    std::set<Mac> macs() const;

private:
    Target target() const;

    std::string name_ = "host";
    ModuleHost& host_;
    std::unique_ptr<HostControl> owned_;
    HostControl& control_;
    std::function<std::string()> host_name_;
    ServiceConfig config_;
};

// The host module with the shutdown of the OS (HOST-2).
std::unique_ptr<Module> make_host_module(ModuleHost& host);

} // namespace wolng
