// SPDX-License-Identifier: AGPL-3.0-or-later
// Module binary for the loader tests (LOAD-6).
#include "sdk/module.hpp"

namespace {

class TestModule final : public wolng::Module {
public:
    const std::string& name() const override { return name_; }
    void configure(const wolng::ServiceConfig&) override {}
    std::optional<wolng::Claim> claims(const wolng::Mac&) override { return std::nullopt; }
    void ask(const wolng::Mac&, std::function<void(std::optional<wolng::Claim>)> done) override { done(std::nullopt); }
    bool supports(const wolng::Target&, wolng::Action, bool) const override { return false; }
    void perform(const wolng::Target&, const wolng::Mac&, const wolng::Request&,
                 std::function<void(wolng::Outcome)> done) override
    {
        done(wolng::Outcome::canceled());
    }
    void list(std::function<void(wolng::Expected<std::vector<wolng::Target>>)> done) override
    {
        done(std::vector<wolng::Target>{});
    }
    void state(const wolng::Target&, std::function<void(wolng::Expected<std::string>)> done) override
    {
        done(std::string("ok"));
    }

private:
    std::string name_ = "test";
};

[[maybe_unused]] std::unique_ptr<wolng::Module> make_test(wolng::ModuleHost&)
{
    return std::make_unique<TestModule>();
}

} // namespace

#if !defined(WOLNG_TEST_NO_ENTRY)
WOLNG_MODULE("test", make_test)
#else
extern "C" WOLNG_MODULE_EXPORT int wolng_other_symbol()
{
    return 1;
}
#endif
