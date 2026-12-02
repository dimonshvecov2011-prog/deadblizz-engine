#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace db::core
{
[[nodiscard]] std::optional<std::string> read_environment_variable(std::string_view name);
} // namespace db::core
