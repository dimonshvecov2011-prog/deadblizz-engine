#include "core/environment.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <optional>
#include <string>
#include <utility>

namespace
{
int set_variable(const std::string& name, const std::optional<std::string>& value)
{
#ifdef _WIN32
    return _putenv_s(name.c_str(), value.has_value() ? value->c_str() : "");
#else
    return value.has_value() ? setenv(name.c_str(), value->c_str(), 1) : unsetenv(name.c_str());
#endif
}

class EnvironmentRestore
{
  public:
    explicit EnvironmentRestore(std::string name)
        : name_(std::move(name)), previous_(db::core::read_environment_variable(name_))
    {
    }

    ~EnvironmentRestore()
    {
        static_cast<void>(set_variable(name_, previous_));
    }

    EnvironmentRestore(const EnvironmentRestore&) = delete;
    EnvironmentRestore& operator=(const EnvironmentRestore&) = delete;

  private:
    std::string name_;
    std::optional<std::string> previous_;
};
} // namespace

TEST_CASE("read_environment_variable returns present values and absence")
{
    constexpr char present_name[] = "DEADBLIZZ_TEST_ENVIRONMENT_PRESENT_72931";
    constexpr char missing_name[] = "DEADBLIZZ_TEST_ENVIRONMENT_MISSING_72931";
    EnvironmentRestore restore_present(present_name);
    EnvironmentRestore restore_missing(missing_name);

    REQUIRE(set_variable(present_name, std::string{"deadblizz-test-value"}) == 0);
    REQUIRE(set_variable(missing_name, std::nullopt) == 0);

    const auto present = db::core::read_environment_variable(present_name);
    REQUIRE(present.has_value());
    CHECK(*present == "deadblizz-test-value");
    CHECK_FALSE(db::core::read_environment_variable(missing_name).has_value());
}
