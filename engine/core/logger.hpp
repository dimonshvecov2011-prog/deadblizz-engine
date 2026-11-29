#pragma once

#include <spdlog/spdlog.h>

#include <cstdlib>

namespace db::core
{
void initialize_logger();
}

#define ASSERT(expression, message)                                                                \
    do                                                                                             \
    {                                                                                              \
        if (!(expression))                                                                         \
        {                                                                                          \
            SPDLOG_CRITICAL(                                                                       \
                "Assertion failed: {} ({}), at {}:{}", #expression, message, __FILE__, __LINE__);  \
            std::abort();                                                                          \
        }                                                                                          \
    } while (false)
