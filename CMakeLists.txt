cmake_minimum_required(VERSION 3.25)

option(DEADBLIZZ_BUILD_CLIENT "Build the SDL3/Vulkan client" ON)
option(DEADBLIZZ_BUILD_TESTS "Build headless simulation tests" ON)
if(DEADBLIZZ_BUILD_CLIENT)
    list(APPEND VCPKG_MANIFEST_FEATURES assets client)
endif()
if(DEADBLIZZ_BUILD_TESTS)
    list(APPEND VCPKG_MANIFEST_FEATURES tests)
endif()

if(DEFINED ENV{VCPKG_ROOT} AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake"
        CACHE STRING "Path to the vcpkg toolchain file")
endif()

project(DeadblizzEngine VERSION 0.6.2 LANGUAGES CXX)

find_package(Git QUIET)
set(_deadblizz_git_hash "unknown")
if(Git_FOUND)
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" rev-parse --short=7 HEAD
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        OUTPUT_VARIABLE _deadblizz_git_hash
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
        RESULT_VARIABLE _deadblizz_git_result
    )
    if(NOT _deadblizz_git_result EQUAL 0 OR _deadblizz_git_hash STREQUAL "")
        set(_deadblizz_git_hash "unknown")
    endif()
endif()
set(DEADBLIZZ_BUILD_VERSION "${PROJECT_VERSION}+${_deadblizz_git_hash}")
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/engine/core/build_info.hpp.in"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/core/build_info.hpp"
    @ONLY
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
option(DEADBLIZZ_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)

find_package(spdlog CONFIG REQUIRED)
find_package(EnTT CONFIG REQUIRED)
find_package(Jolt CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(unofficial-enet CONFIG REQUIRED)
if(DEADBLIZZ_BUILD_CLIENT)
    find_package(fastgltf CONFIG REQUIRED)
    find_package(Stb REQUIRED)
endif()
if(DEADBLIZZ_BUILD_CLIENT)
    find_package(SDL3 CONFIG REQUIRED)
    find_package(imgui CONFIG REQUIRED)
    find_package(imguizmo CONFIG REQUIRED)
    find_package(volk CONFIG REQUIRED)
    find_package(VulkanHeaders CONFIG REQUIRED)
    find_package(VulkanMemoryAllocator CONFIG REQUIRED)

    set(_deadblizz_glslc_hints)
    if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_HOST_TRIPLET)
        list(APPEND _deadblizz_glslc_hints
            "${VCPKG_INSTALLED_DIR}/${VCPKG_HOST_TRIPLET}/tools/shaderc")
    endif()
    find_program(DEADBLIZZ_GLSLC_EXECUTABLE NAMES glslc glslc.exe
        HINTS ${_deadblizz_glslc_hints}
        REQUIRED)
endif()

add_library(deadblizz_core STATIC
    engine/core/environment.cpp
    engine/core/logger.cpp
    engine/core/timer.cpp
)
target_include_directories(deadblizz_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/engine"
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
)
target_link_libraries(deadblizz_core PUBLIC spdlog::spdlog)

add_library(deadblizz_sim STATIC
    engine/sim/simulation.cpp
    engine/sim/scene.cpp
    engine/sim/scene_history.cpp
    engine/sim/chunks.cpp
    engine/sim/physics_world.cpp
)
target_include_directories(deadblizz_sim PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/engine"
    "${CMAKE_CURRENT_SOURCE_DIR}/game"
)
target_link_libraries(deadblizz_sim PUBLIC deadblizz_core EnTT::EnTT
    PRIVATE Jolt::Jolt nlohmann_json::nlohmann_json)

add_library(deadblizz_game_shared INTERFACE)
target_include_directories(deadblizz_game_shared INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/game")

add_library(deadblizz_network_protocol STATIC game/shared/network_protocol.cpp)
target_include_directories(deadblizz_network_protocol PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/game")

add_library(deadblizz_network_client STATIC game/client/network_client.cpp)
target_include_directories(deadblizz_network_client PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/engine"
    "${CMAKE_CURRENT_SOURCE_DIR}/game")
target_link_libraries(deadblizz_network_client PUBLIC
    deadblizz_sim deadblizz_game_shared deadblizz_net deadblizz_network_protocol)

add_library(deadblizz_network_server STATIC game/server/network_server.cpp)
target_include_directories(deadblizz_network_server PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/engine"
    "${CMAKE_CURRENT_SOURCE_DIR}/game")
target_link_libraries(deadblizz_network_server PUBLIC
    deadblizz_sim deadblizz_game_shared deadblizz_net deadblizz_network_protocol)

add_library(deadblizz_net STATIC
    engine/net/transport.cpp
    engine/net/in_memory_transport.cpp
    engine/net/lossy_transport.cpp
)
target_include_directories(deadblizz_net PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
target_link_libraries(deadblizz_net PUBLIC unofficial::enet::enet)
if(WIN32)
    target_link_libraries(deadblizz_net PUBLIC ws2_32 winmm)
endif()

if(DEADBLIZZ_BUILD_CLIENT)
    add_library(deadblizz_assets STATIC
        engine/assets/gltf_loader.cpp
        engine/assets/asset_registry.cpp
    )
    target_include_directories(deadblizz_assets PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
    target_include_directories(deadblizz_assets SYSTEM PRIVATE "${Stb_INCLUDE_DIR}")
    target_link_libraries(deadblizz_assets PRIVATE fastgltf::fastgltf)

    add_library(deadblizz_platform STATIC
        engine/platform/input.cpp
        engine/platform/window.cpp
    )
    target_include_directories(deadblizz_platform PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
    target_link_libraries(deadblizz_platform
        PUBLIC SDL3::SDL3
        PRIVATE deadblizz_core
    )
endif()

add_executable(deadblizz_server
    game/server/main.cpp
)
target_link_libraries(deadblizz_server PRIVATE
    deadblizz_core deadblizz_sim deadblizz_game_shared deadblizz_network_server)

if(DEADBLIZZ_BUILD_TESTS)
    enable_testing()
    find_package(Catch2 CONFIG REQUIRED)
    add_executable(deadblizz_environment_tests tests/environment_tests.cpp)
    target_link_libraries(deadblizz_environment_tests PRIVATE deadblizz_core Catch2::Catch2WithMain)
    target_include_directories(deadblizz_environment_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/engine")
    add_test(NAME deadblizz_environment_tests COMMAND deadblizz_environment_tests)
    add_executable(deadblizz_sim_tests tests/simulation_tests.cpp)
    target_link_libraries(deadblizz_sim_tests PRIVATE deadblizz_sim Catch2::Catch2WithMain)
    target_include_directories(deadblizz_sim_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/engine")
    add_test(NAME deadblizz_sim_tests COMMAND deadblizz_sim_tests)
    add_executable(deadblizz_scene_tests tests/scene_tests.cpp)
    target_link_libraries(deadblizz_scene_tests PRIVATE deadblizz_sim Catch2::Catch2WithMain)
    target_include_directories(deadblizz_scene_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/engine"
        "${CMAKE_CURRENT_SOURCE_DIR}/game")
    add_test(NAME deadblizz_scene_tests COMMAND deadblizz_scene_tests)
    add_executable(deadblizz_network_tests
        tests/network_protocol_tests.cpp
        tests/network_transport_tests.cpp
        tests/network_server_tests.cpp
        tests/network_client_tests.cpp
    )
    target_link_libraries(deadblizz_network_tests PRIVATE
        deadblizz_network_client deadblizz_network_server Catch2::Catch2WithMain)
    target_include_directories(deadblizz_network_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/engine"
        "${CMAKE_CURRENT_SOURCE_DIR}/game")
    add_test(NAME deadblizz_network_tests COMMAND deadblizz_network_tests)
    add_executable(deadblizz_net_bot tools/net_bot.cpp)
    target_link_libraries(deadblizz_net_bot PRIVATE deadblizz_network_client)
    target_include_directories(deadblizz_net_bot PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/engine"
        "${CMAKE_CURRENT_SOURCE_DIR}/game")
    if(DEADBLIZZ_BUILD_CLIENT)
        add_executable(deadblizz_asset_tests tests/asset_registry_tests.cpp)
        target_link_libraries(deadblizz_asset_tests PRIVATE deadblizz_assets Catch2::Catch2WithMain)
        target_include_directories(deadblizz_asset_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/engine")
        add_test(NAME deadblizz_asset_tests COMMAND deadblizz_asset_tests)
    endif()
    set_tests_properties(deadblizz_sim_tests deadblizz_scene_tests deadblizz_network_tests PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(deadblizz_environment_tests PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    if(DEADBLIZZ_BUILD_CLIENT)
        set_tests_properties(deadblizz_asset_tests PROPERTIES
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
    add_test(NAME deadblizz_server_scene
        COMMAND deadblizz_server --scene "${CMAKE_CURRENT_SOURCE_DIR}/assets/scenes/test.dbscene"
            --validate-only)
    set_tests_properties(deadblizz_server_scene PROPERTIES
        PASS_REGULAR_EXPRESSION "Loaded scene.*7 entities")
    if(UNIX)
        find_package(Python3 COMPONENTS Interpreter REQUIRED)
        add_test(NAME deadblizz_network_smoke
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/net_smoke.py"
                --server "$<TARGET_FILE:deadblizz_server>"
                --client "$<TARGET_FILE:deadblizz_net_bot>"
                --scene "${CMAKE_CURRENT_SOURCE_DIR}/assets/scenes/test.dbscene")
        set_tests_properties(deadblizz_network_smoke PROPERTIES TIMEOUT 60)
    endif()
endif()

if(DEADBLIZZ_BUILD_CLIENT)
    add_library(deadblizz_renderer STATIC
        engine/renderer/vulkan_context.cpp
        engine/renderer/vulkan_context_device.cpp
        engine/renderer/swapchain.cpp
        engine/renderer/frame_context.cpp
        engine/renderer/pipeline.cpp
        engine/renderer/buffer.cpp
        engine/renderer/image.cpp
        engine/renderer/upload_context.cpp
        engine/renderer/renderer.cpp
        engine/renderer/scene_renderer.cpp
        engine/renderer/scene_renderer_record.cpp
        engine/renderer/scene_renderer_resources.cpp
        engine/renderer/scene_renderer_assets.cpp
        engine/renderer/scene_renderer_shadow.cpp
        engine/renderer/imgui_layer.cpp
    )
    target_include_directories(deadblizz_renderer PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
    target_link_libraries(deadblizz_renderer
        PUBLIC
            deadblizz_core
            SDL3::SDL3
            volk::volk
            volk::volk_headers
            Vulkan::Headers
            GPUOpen::VulkanMemoryAllocator
        PRIVATE
            deadblizz_assets
            imgui::imgui
    )
    if(DEADBLIZZ_BUILD_TESTS)
        add_executable(deadblizz_performance_tests tests/performance_tests.cpp)
        target_link_libraries(deadblizz_performance_tests PRIVATE
            deadblizz_renderer Catch2::Catch2WithMain)
        target_include_directories(deadblizz_performance_tests PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/engine")
        add_test(NAME deadblizz_performance_tests COMMAND deadblizz_performance_tests)
    endif()

    add_library(deadblizz_editor STATIC
        engine/editor/scene_editor.cpp
        engine/editor/scene_editor_ui.cpp
        engine/editor/editor_math.cpp
    )
    target_include_directories(deadblizz_editor PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
    target_link_libraries(deadblizz_editor
        PUBLIC
            deadblizz_sim
            deadblizz_game_shared
            deadblizz_assets
            deadblizz_platform
            deadblizz_renderer
        PRIVATE
            imgui::imgui
            imguizmo::imguizmo
    )
    if(DEADBLIZZ_BUILD_TESTS)
        add_executable(deadblizz_editor_tests tests/editor_tests.cpp)
        target_link_libraries(deadblizz_editor_tests PRIVATE deadblizz_editor Catch2::Catch2WithMain)
        target_include_directories(deadblizz_editor_tests PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/engine"
            "${CMAKE_CURRENT_SOURCE_DIR}/game")
        add_test(NAME deadblizz_editor_tests COMMAND deadblizz_editor_tests)
        set_tests_properties(deadblizz_editor_tests PROPERTIES
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()

    add_library(deadblizz_engine STATIC
        engine/application.cpp
        engine/renderer/camera_controller.cpp
    )
    add_library(Deadblizz::Engine ALIAS deadblizz_engine)
    target_include_directories(deadblizz_engine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
    target_link_libraries(deadblizz_engine
        PUBLIC
            deadblizz_core
            deadblizz_sim
            deadblizz_game_shared
            deadblizz_network_client
            deadblizz_net
            deadblizz_network_protocol
            deadblizz_platform
            deadblizz_renderer
            deadblizz_editor
        PRIVATE
            deadblizz_assets
    )

    add_executable(deadblizz game/client/main.cpp)
    target_link_libraries(deadblizz PRIVATE Deadblizz::Engine deadblizz_game_shared)

    set(_shader_source_dir "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
    set(_shader_output_dir "${CMAKE_CURRENT_BINARY_DIR}/generated/shaders")
    set(_vertex_spv "${_shader_output_dir}/scene.vert.spv")
    set(_fragment_spv "${_shader_output_dir}/scene.frag.spv")
    set(_shadow_vertex_spv "${_shader_output_dir}/shadow.vert.spv")
    set(_shadow_fragment_spv "${_shader_output_dir}/shadow.frag.spv")

    add_custom_command(
        OUTPUT "${_vertex_spv}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_shader_output_dir}"
        COMMAND "${DEADBLIZZ_GLSLC_EXECUTABLE}"
            "${_shader_source_dir}/scene.vert" -o "${_vertex_spv}"
        DEPENDS "${_shader_source_dir}/scene.vert"
        VERBATIM
    )
    add_custom_command(
        OUTPUT "${_fragment_spv}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_shader_output_dir}"
        COMMAND "${DEADBLIZZ_GLSLC_EXECUTABLE}"
            "${_shader_source_dir}/scene.frag" -o "${_fragment_spv}"
        DEPENDS "${_shader_source_dir}/scene.frag"
        VERBATIM
    )
    add_custom_command(
        OUTPUT "${_shadow_vertex_spv}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_shader_output_dir}"
        COMMAND "${DEADBLIZZ_GLSLC_EXECUTABLE}"
            "${_shader_source_dir}/shadow.vert" -o "${_shadow_vertex_spv}"
        DEPENDS "${_shader_source_dir}/shadow.vert"
        VERBATIM
    )
    add_custom_command(
        OUTPUT "${_shadow_fragment_spv}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_shader_output_dir}"
        COMMAND "${DEADBLIZZ_GLSLC_EXECUTABLE}"
            "${_shader_source_dir}/shadow.frag" -o "${_shadow_fragment_spv}"
        DEPENDS "${_shader_source_dir}/shadow.frag"
        VERBATIM
    )
    add_custom_target(deadblizz_shaders DEPENDS
        "${_vertex_spv}"
        "${_fragment_spv}"
        "${_shadow_vertex_spv}"
        "${_shadow_fragment_spv}"
    )
    add_dependencies(deadblizz deadblizz_shaders)
    add_custom_command(TARGET deadblizz POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:deadblizz>/shaders"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${_vertex_spv}" "$<TARGET_FILE_DIR:deadblizz>/shaders/scene.vert.spv"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${_fragment_spv}" "$<TARGET_FILE_DIR:deadblizz>/shaders/scene.frag.spv"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${_shadow_vertex_spv}" "$<TARGET_FILE_DIR:deadblizz>/shaders/shadow.vert.spv"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${_shadow_fragment_spv}" "$<TARGET_FILE_DIR:deadblizz>/shaders/shadow.frag.spv"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:deadblizz>/assets"
        VERBATIM
    )
endif()

function(deadblizz_configure_warnings target_name)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE /utf-8 /W4)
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
deadblizz_configure_warnings(deadblizz_net)
deadblizz_configure_warnings(deadblizz_network_protocol)
deadblizz_configure_warnings(deadblizz_network_client)
deadblizz_configure_warnings(deadblizz_network_server)
if(DEADBLIZZ_BUILD_CLIENT)
    deadblizz_configure_warnings(deadblizz_assets)
endif()
deadblizz_configure_warnings(deadblizz_server)
if(DEADBLIZZ_BUILD_TESTS)
    deadblizz_configure_warnings(deadblizz_sim_tests)
    deadblizz_configure_warnings(deadblizz_scene_tests)
    deadblizz_configure_warnings(deadblizz_network_tests)
    deadblizz_configure_warnings(deadblizz_net_bot)
    deadblizz_configure_warnings(deadblizz_environment_tests)
    if(DEADBLIZZ_BUILD_CLIENT)
        deadblizz_configure_warnings(deadblizz_asset_tests)
        if(TARGET deadblizz_editor_tests)
            deadblizz_configure_warnings(deadblizz_editor_tests)
        endif()
    endif()
endif()
if(DEADBLIZZ_BUILD_CLIENT)
    deadblizz_configure_warnings(deadblizz_renderer)
    deadblizz_configure_warnings(deadblizz_platform)
    deadblizz_configure_warnings(deadblizz_editor)
    deadblizz_configure_warnings(deadblizz_engine)
    deadblizz_configure_warnings(deadblizz)
endif()

if(MSVC)
    if(TARGET deadblizz)
        target_link_options(deadblizz PRIVATE "$<$<CONFIG:Debug>:/DEBUG:FASTLINK>")
    endif()
    target_link_options(deadblizz_server PRIVATE "$<$<CONFIG:Debug>:/DEBUG:FASTLINK>")
    foreach(_deadblizz_auxiliary_target IN ITEMS
        deadblizz_environment_tests
        deadblizz_sim_tests
        deadblizz_scene_tests
        deadblizz_network_tests
        deadblizz_net_bot
        deadblizz_asset_tests
        deadblizz_performance_tests
        deadblizz_editor_tests
    )
        if(TARGET ${_deadblizz_auxiliary_target})
            target_link_options(${_deadblizz_auxiliary_target} PRIVATE
                "$<$<CONFIG:Debug>:/INCREMENTAL:NO>")
        endif()
    endforeach()
endif()
