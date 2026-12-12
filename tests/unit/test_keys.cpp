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

#include "core/keys.hpp"

#include <gtest/gtest.h>

using namespace wolng;

namespace {

IniDocument doc(const std::string& text)
{
    const auto r = parse_ini(text, "k");
    EXPECT_TRUE(r.errors.empty());
    return r.document;
}

} // namespace

TEST(Keys, KeyId)
{
    EXPECT_EQ(parse_keyid("1"), 1U);
    EXPECT_EQ(parse_keyid("16777215"), 16777215U);
    EXPECT_FALSE(parse_keyid("0"));
    EXPECT_FALSE(parse_keyid("16777216"));
    EXPECT_FALSE(parse_keyid("a"));
}

TEST(Keys, Secret)
{
    const auto ok = parse_secret("gezd gnbv gy3t qojq gezd gnbv gy3t qojq==");
    ASSERT_TRUE(ok);
    EXPECT_EQ(ok->bytes().size(), 20U);
    EXPECT_EQ(parse_secret("GEZD!").error().id, "err_key_bad_base32");
    EXPECT_EQ(parse_secret("GEZDGNBV").error(), make_error("err_key_bad_length", {"10", "64"}));
    EXPECT_EQ(parse_secret(std::string(104, 'A')).error().id, "err_key_bad_length");
    EXPECT_TRUE(parse_secret(std::string(16, 'A')));
}

TEST(Keys, SecretLifetime)
{
    Secret a(std::vector<std::uint8_t>{1, 2, 3});
    Secret b(a);
    EXPECT_EQ(a, b);
    Secret c;
    EXPECT_TRUE(c.empty());
    c = b;
    EXPECT_EQ(c, a);
    Secret& same_c = c;
    c = same_c;
    EXPECT_EQ(c, a);
    Secret d(std::move(c));
    EXPECT_EQ(d, a);
    Secret e;
    e = std::move(d);
    EXPECT_EQ(e, a);
    Secret& same_e = e;
    e = std::move(same_e);
    e.clear();
    EXPECT_TRUE(e.empty());
    secure_zero(nullptr, 0);
}

TEST(Keys, LoadAndWrite)
{
    const auto r = load_keys(doc("[key 7]\nsecret = GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ\ncomment = phone\n"
                                 "[key 9]\nsecret = MFRGGZDFMZTWQ2LK\n"));
    ASSERT_TRUE(r.errors.empty());
    ASSERT_EQ(r.keys.size(), 2U);
    EXPECT_EQ(r.keys.at(7).comment, "phone");
    EXPECT_EQ(write_ini(keys_document(r.keys)),
              "[key 7]\nsecret = GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ\ncomment = phone\n\n"
              "[key 9]\nsecret = MFRGGZDFMZTWQ2LK\n");
}

TEST(Keys, LoadErrors)
{
    const auto r = load_keys(doc("[key 0]\n[target 1]\n[key 1]\nsecret = MFRGGZDFMZTWQ2LK\n[key 1]\n"
                                 "[key 2]\nsecret = !!\nfoo = 1\n[key 3]\ncomment = x\n"));
    std::vector<std::string> ids;
    for (const auto& e : r.errors) {
        ids.push_back(e.id);
    }
    EXPECT_EQ(ids,
              (std::vector<std::string>{"err_store_bad_section", "err_store_bad_section", "err_store_duplicate_section",
                                        "err_store_bad_value", "err_store_unknown_key", "err_store_missing_secret",
                                        "err_store_missing_secret"}));
    EXPECT_EQ(r.keys.size(), 1U);
}

TEST(Keys, Targets)
{
    const auto r = load_targets(doc("[target host]\nkeyids = 1\nkeyids = 2\nkeyids = 1\nstart_without_totp = yes\n"
                                    "[target docker:web]\n"));
    ASSERT_TRUE(r.errors.empty());
    const auto& host = r.targets.at("host");
    EXPECT_EQ(host.keyids, (std::vector<std::uint32_t>{1, 2}));
    EXPECT_TRUE(host.start_without_totp);
    EXPECT_TRUE(host.allows(2));
    EXPECT_FALSE(host.allows(3));
    EXPECT_FALSE(r.targets.at("docker:web").start_without_totp);
    EXPECT_EQ(targets_using(r.targets, 1), (std::vector<std::string>{"host"}));
    EXPECT_TRUE(targets_using(r.targets, 5).empty());
    EXPECT_EQ(write_ini(targets_document(r.targets)),
              "[target docker:web]\nstart_without_totp = no\n\n"
              "[target host]\nkeyids = 1\nkeyids = 2\nstart_without_totp = yes\n");
}

TEST(Keys, TargetErrors)
{
    const auto r = load_targets(doc("[target]\n[key 1]\n[target a]\nkeyids = 0\nstart_without_totp = 2\nx = 1\n"
                                    "[target a]\n"));
    std::vector<std::string> ids;
    for (const auto& e : r.errors) {
        ids.push_back(e.id);
    }
    EXPECT_EQ(
        ids, (std::vector<std::string>{"err_store_bad_section", "err_store_bad_section", "err_store_bad_value",
                                       "err_store_bad_value", "err_store_unknown_key", "err_store_duplicate_section"}));
}

TEST(Keys, SecretErrors)
{
    const auto r = load_secrets(doc("[key 1]\n[secret a]\nvalue = x\n[secret a]\nvalue = y\n"
                                    "[secret b]\nother = 1\n[secret c]\nvalue = z\n"));
    std::vector<std::string> ids;
    for (const auto& e : r.errors) {
        ids.push_back(e.id);
    }
    EXPECT_EQ(ids, (std::vector<std::string>{"err_store_bad_section", "err_store_duplicate_section",
                                             "err_store_unknown_key", "err_store_missing_secret"}));
    EXPECT_EQ(r.secrets.size(), 2U);
}
