#include "application.hpp"
#include "core/logger.hpp"

#include <cstdlib>

int main()
{
    db::core::initialize_logger();

    db::Application application;
    if (!application.init())
    {
        return EXIT_FAILURE;
    }

    application.run();
    application.shutdown();
    return EXIT_SUCCESS;
}
