cmake_minimum_required(VERSION 3.25)

if(DEFINED ENV{VCPKG_ROOT} AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake"
        CACHE STRING "Path to the vcpkg toolchain file")
endif()

project(DeadblizzEngine VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(DEADBLIZZ_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)

find_package(spdlog CONFIG REQUIRED)
find_package(SDL3 CONFIG REQUIRED)

add_library(deadblizz_engine STATIC
    engine/core/logger.cpp
    engine/core/timer.cpp
    engine/platform/input.cpp
    engine/platform/window.cpp
    engine/application.cpp
)

add_library(Deadblizz::Engine ALIAS deadblizz_engine)

target_include_directories(deadblizz_engine
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/engine>
)

target_link_libraries(deadblizz_engine
    PUBLIC
        SDL3::SDL3
        spdlog::spdlog
)

add_executable(deadblizz game/main.cpp)
target_link_libraries(deadblizz PRIVATE Deadblizz::Engine)

if(MSVC)
    target_compile_options(deadblizz_engine PRIVATE /W4)
    target_compile_options(deadblizz PRIVATE /W4)
    if(DEADBLIZZ_WARNINGS_AS_ERRORS)
        target_compile_options(deadblizz_engine PRIVATE /WX)
        target_compile_options(deadblizz PRIVATE /WX)
    endif()
else()
    target_compile_options(deadblizz_engine PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(deadblizz PRIVATE -Wall -Wextra -Wpedantic)
    if(DEADBLIZZ_WARNINGS_AS_ERRORS)
        target_compile_options(deadblizz_engine PRIVATE -Werror)
        target_compile_options(deadblizz PRIVATE -Werror)
    endif()
endif()
