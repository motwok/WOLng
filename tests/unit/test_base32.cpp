// SPDX-License-Identifier: AGPL-3.0-or-later
#include "core/base32.hpp"

#include <gtest/gtest.h>

#include <string>

using namespace wolng;

namespace {

std::vector<std::uint8_t> bytes(const std::string& s)
{
    return {s.begin(), s.end()};
}

} // namespace

TEST(Base32, Rfc4648Vectors)
{
    const std::pair<const char*, const char*> vectors[] = {
        {"", ""},
        {"f", "MY"},
        {"fo", "MZXQ"},
        {"foo", "MZXW6"},
        {"foob", "MZXW6YQ"},
        {"fooba", "MZXW6YTB"},
        {"foobar", "MZXW6YTBOI"},
    };
    for (const auto& [plain, encoded] : vectors) {
        EXPECT_EQ(base32_encode(bytes(plain)), encoded);
        EXPECT_EQ(base32_decode(encoded), bytes(plain));
    }
}

TEST(Base32, DecodeIsLenient)
{
    EXPECT_EQ(base32_decode("mzxw 6ytb oi======"), bytes("foobar"));
    EXPECT_EQ(base32_decode("MZXW6YTBOI   "), bytes("foobar"));
}

TEST(Base32, DecodeRejectsInvalid)
{
    EXPECT_FALSE(base32_decode("MZXW1"));
    EXPECT_FALSE(base32_decode("MZ=XW"));
    EXPECT_FALSE(base32_decode("MZ-XW"));
}
