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

#include "service/module_loading.hpp"
#include "unit/fakes.hpp"

#include <gtest/gtest.h>

#include <map>

using namespace wolng;
using namespace wolng::test;

namespace {

std::unique_ptr<Module> make_none(ModuleHost&)
{
    return nullptr;
}

const ModuleEntry* relay_entry()
{
    static const ModuleEntry e{module_abi, version_string, "relay", make_none};
    return &e;
}
const ModuleEntry* old_abi()
{
    static const ModuleEntry e{module_abi + 1, version_string, "x", make_none};
    return &e;
}
const ModuleEntry* other_release()
{
    static const ModuleEntry e{module_abi, "0.0.0-other", "x", make_none};
    return &e;
}
const ModuleEntry* builtin_name()
{
    static const ModuleEntry e{module_abi, version_string, "host", make_none};
    return &e;
}

ModuleLoader::Entry entry_of(const ModuleEntry* (*fn)())
{
    return reinterpret_cast<ModuleLoader::Entry>(fn);
}

class FakeLoader : public ModuleLoader {
public:
    const std::string& directory() const override { return dir; }
    Status check_trust(const std::string& path) override
    {
        if (untrusted == path) {
            return make_error("err_not_trusted", {path});
        }
        return ok_status();
    }
    Expected<std::vector<std::string>> files() override { return list; }
    Expected<Entry> load(const std::string& path) override { return entries.at(path); }

    std::string dir = "/m";
    std::string untrusted;
    Expected<std::vector<std::string>> list = std::vector<std::string>{};
    std::map<std::string, Expected<Entry>> entries;
};

struct Loading : ::testing::Test {
    CaptureSink sink;
    Logger log{sink, Level::debug};
    FakeLoader loader;
};

} // namespace

TEST_F(Loading, LoadsAndSkips)
{
    loader.list = std::vector<std::string>{"/m/a", "/m/b", "/m/c", "/m/d", "/m/e", "/m/f", "/m/g"};
    loader.entries = {{"/m/a", entry_of(relay_entry)},
                      {"/m/b", make_error("err_module_load", {"/m/b", "bad"})},
                      {"/m/c", make_error("err_module_entry", {"/m/c"})},
                      {"/m/d", entry_of(old_abi)},
                      {"/m/e", entry_of(other_release)},
                      {"/m/f", entry_of(builtin_name)},
                      {"/m/g", entry_of(relay_entry)}};
    const auto r = load_modules(loader, {"host", "command"}, log);
    ASSERT_EQ(r.factories.size(), 1U);
    FakeModuleHost host;
    EXPECT_EQ(r.factories[0](host), nullptr);
    ASSERT_EQ(r.infos.size(), 7U);
    EXPECT_EQ(r.infos[0].name, "relay");
    EXPECT_EQ(r.infos[0].version, version_string);
    EXPECT_FALSE(r.infos[0].skipped);
    EXPECT_EQ(r.infos[1].name, "b");
    EXPECT_EQ(r.infos[1].skipped->id, "err_module_load");
    EXPECT_EQ(sink.field("module_loaded", "name"), "relay");
    EXPECT_EQ(sink.field("module_loaded", "priority"), "0");
    std::vector<std::string> reasons;
    for (const auto& e : sink.events) {
        if (e.name == "module_skipped") {
            reasons.push_back(*e.find("reason"));
        }
    }
    EXPECT_EQ(reasons,
              (std::vector<std::string>{"load_failed", "no_entry", "abi", "release", "duplicate", "duplicate"}));
    EXPECT_EQ(sink.last("module_skipped")->level, Level::warn);
}

TEST_F(Loading, InsecureFolder)
{
    loader.untrusted = "/m";
    EXPECT_TRUE(load_modules(loader, {}, log).infos.empty());
    EXPECT_EQ(sink.field("module_dir_insecure", "directory"), "/m");
    EXPECT_EQ(sink.last("module_dir_insecure")->level, Level::error);

    loader.untrusted = "/m/a";
    loader.list = std::vector<std::string>{"/m/a"};
    EXPECT_TRUE(load_modules(loader, {}, log).infos.empty());
    loader.list = make_error("err_file", {"opendir", "/m", "x"});
    EXPECT_TRUE(load_modules(loader, {}, log).infos.empty());
    EXPECT_EQ(sink.count("module_dir_insecure"), 3U);
}
