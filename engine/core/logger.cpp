#include "core/logger.hpp"

namespace db::core
{
void initialize_logger()
{
    spdlog::set_pattern("%^[%T] %l%$ %v");
    spdlog::set_level(spdlog::level::info);
}
} // namespace db::core
