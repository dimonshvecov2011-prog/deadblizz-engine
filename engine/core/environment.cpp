#include "core/environment.hpp"

#include <cstdlib>
#include <string>

namespace db::core
{
std::optional<std::string> read_environment_variable(std::string_view name)
{
    if (name.empty() || name.find('\0') != std::string_view::npos)
    {
        return std::nullopt;
    }

    const std::string key(name);
#ifdef _WIN32
    char* raw_value = nullptr;
    std::size_t value_size = 0;
    const auto status = _dupenv_s(&raw_value, &value_size, key.c_str());
    if (status != 0 || raw_value == nullptr)
    {
        std::free(raw_value);
        return std::nullopt;
    }
    std::string value(raw_value);
    std::free(raw_value);
    return value;
#else
    const char* raw_value = std::getenv(key.c_str());
    if (raw_value == nullptr)
    {
        return std::nullopt;
    }
    return std::string(raw_value);
#endif
}
} // namespace db::core
