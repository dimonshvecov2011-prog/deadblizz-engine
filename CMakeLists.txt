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

add_library(deadblizz_core STATIC
    engine/core/logger.cpp
    engine/core/timer.cpp
)
target_include_directories(deadblizz_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
target_link_libraries(deadblizz_core PUBLIC spdlog::spdlog)

add_library(deadblizz_sim STATIC
    engine/sim/simulation.cpp
)
target_include_directories(deadblizz_sim PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
target_link_libraries(deadblizz_sim PUBLIC deadblizz_core)

add_library(deadblizz_game_shared INTERFACE)
target_include_directories(deadblizz_game_shared INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/game")

add_library(deadblizz_engine STATIC
    engine/application.cpp
    engine/platform/input.cpp
    engine/platform/window.cpp
)
add_library(Deadblizz::Engine ALIAS deadblizz_engine)
target_include_directories(deadblizz_engine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
target_link_libraries(deadblizz_engine
    PUBLIC
        deadblizz_core
        deadblizz_sim
        deadblizz_game_shared
        SDL3::SDL3
)

add_executable(deadblizz game/client/main.cpp)
target_link_libraries(deadblizz PRIVATE Deadblizz::Engine deadblizz_game_shared)

add_executable(deadblizz_server game/server/main.cpp)
target_link_libraries(deadblizz_server PRIVATE deadblizz_core deadblizz_sim deadblizz_game_shared)

function(deadblizz_configure_warnings target_name)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE /W4)
        if(DEADBLIZZ_WARNINGS_AS_ERRORS)
            target_compile_options(${target_name} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wpedantic)
        if(DEADBLIZZ_WARNINGS_AS_ERRORS)
            target_compile_options(${target_name} PRIVATE -Werror)
        endif()
    endif()
endfunction()

deadblizz_configure_warnings(deadblizz_core)
deadblizz_configure_warnings(deadblizz_sim)
deadblizz_configure_warnings(deadblizz_engine)
deadblizz_configure_warnings(deadblizz)
deadblizz_configure_warnings(deadblizz_server)
