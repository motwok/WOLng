// SPDX-License-Identifier: AGPL-3.0-or-later
#include "core/log.hpp"

#include <gtest/gtest.h>

using namespace wolng;

namespace {

class Capture : public LogSink {
public:
    void write(const Event& e) override { events.push_back(e); }
    std::vector<Event> events;
};

} // namespace

TEST(Log, Levels)
{
    for (auto l : {Level::debug, Level::info, Level::warn, Level::error}) {
        EXPECT_EQ(parse_level(level_name(l)), l);
    }
    EXPECT_FALSE(parse_level("verbose"));
}

TEST(Log, EventIds)
{
    EXPECT_EQ(event_id("started"), 1000U);
    EXPECT_EQ(event_id("forward_failed"), 3001U);
    EXPECT_EQ(event_id("nope"), 0U);
}

TEST(Log, DiscardLevel)
{
    EXPECT_EQ(discard_level("unknown_target"), Level::debug);
    EXPECT_EQ(discard_level("duplicate"), Level::debug);
    EXPECT_EQ(discard_level("replayed"), Level::debug);
    EXPECT_EQ(discard_level("action_not_supported"), Level::warn);
    EXPECT_EQ(discard_level("code_invalid"), Level::info);
}

TEST(Log, Format)
{
    Event e{"discarded", Level::info, {}};
    e.add("src", "10.0.0.1:9").add("reason", "code_invalid").add("text", "a \"b\"\\\n\r\t").add("empty", "");
    e.add("eq", "a=b");
    EXPECT_EQ(format_event(e),
              "discarded src=10.0.0.1:9 reason=code_invalid text=\"a \\\"b\\\"\\\\\\n\\r\\t\" empty=\"\" eq=\"a=b\"");
    ASSERT_NE(e.find("reason"), nullptr);
    EXPECT_EQ(*e.find("reason"), "code_invalid");
    EXPECT_EQ(e.find("keyid"), nullptr);
}

TEST(Log, LoggerFilters)
{
    Capture sink;
    Logger log(sink, Level::warn);
    EXPECT_EQ(log.level(), Level::warn);
    EXPECT_FALSE(log.enabled(Level::info));
    EXPECT_TRUE(log.enabled(Level::error));
    log.write(Event{"a", Level::info, {}});
    log.write(Event{"b", Level::warn, {}});
    log.set_level(Level::debug);
    log.write(Event{"c", Level::debug, {}});
    ASSERT_EQ(sink.events.size(), 2U);
    EXPECT_EQ(sink.events[0].name, "b");
    EXPECT_EQ(sink.events[1].name, "c");
}
