cmake_minimum_required(VERSION 3.25)

option(DEADBLIZZ_BUILD_CLIENT "Build the SDL3/Vulkan client" ON)
option(DEADBLIZZ_BUILD_TESTS "Build headless simulation tests" ON)
list(APPEND VCPKG_MANIFEST_FEATURES assets)
if(DEADBLIZZ_BUILD_CLIENT)
    list(APPEND VCPKG_MANIFEST_FEATURES client)
endif()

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
find_package(EnTT CONFIG REQUIRED)
find_package(Jolt CONFIG REQUIRED)
if(DEADBLIZZ_BUILD_CLIENT)
    find_package(fastgltf CONFIG REQUIRED)
    find_package(Stb REQUIRED)
endif()
if(DEADBLIZZ_BUILD_CLIENT)
    find_package(SDL3 CONFIG REQUIRED)
    find_package(imgui CONFIG REQUIRED)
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
    engine/core/logger.cpp
    engine/core/timer.cpp
)
target_include_directories(deadblizz_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
target_link_libraries(deadblizz_core PUBLIC spdlog::spdlog)

add_library(deadblizz_sim STATIC
    engine/sim/simulation.cpp
    engine/sim/chunks.cpp
    engine/sim/physics_world.cpp
)
target_include_directories(deadblizz_sim PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/engine"
    "${CMAKE_CURRENT_SOURCE_DIR}/game"
)
target_link_libraries(deadblizz_sim PUBLIC deadblizz_core EnTT::EnTT PRIVATE Jolt::Jolt)

add_library(deadblizz_game_shared INTERFACE)
target_include_directories(deadblizz_game_shared INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/game")

if(DEADBLIZZ_BUILD_CLIENT)
    add_library(deadblizz_assets STATIC engine/assets/gltf_loader.cpp)
    target_include_directories(deadblizz_assets PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
    target_include_directories(deadblizz_assets SYSTEM PRIVATE "${Stb_INCLUDE_DIR}")
    target_link_libraries(deadblizz_assets PRIVATE fastgltf::fastgltf)
endif()

add_executable(deadblizz_server game/server/main.cpp)
target_link_libraries(deadblizz_server PRIVATE deadblizz_core deadblizz_sim deadblizz_game_shared)

if(DEADBLIZZ_BUILD_TESTS)
    enable_testing()
    find_package(Catch2 CONFIG REQUIRED)
    add_executable(deadblizz_sim_tests tests/simulation_tests.cpp)
    target_link_libraries(deadblizz_sim_tests PRIVATE deadblizz_sim Catch2::Catch2WithMain)
    target_include_directories(deadblizz_sim_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/engine")
    add_test(NAME deadblizz_sim_tests COMMAND deadblizz_sim_tests)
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

    add_library(deadblizz_engine STATIC
        engine/application.cpp
        engine/renderer/camera_controller.cpp
        engine/platform/input.cpp
        engine/platform/window.cpp
        game/client/gltf_test_chunk_loader.cpp
    )
    add_library(Deadblizz::Engine ALIAS deadblizz_engine)
    target_include_directories(deadblizz_engine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/engine")
    target_link_libraries(deadblizz_engine
        PUBLIC
            deadblizz_core
            deadblizz_sim
            deadblizz_game_shared
            deadblizz_renderer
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
if(DEADBLIZZ_BUILD_CLIENT)
    deadblizz_configure_warnings(deadblizz_assets)
endif()
deadblizz_configure_warnings(deadblizz_server)
if(DEADBLIZZ_BUILD_TESTS)
    deadblizz_configure_warnings(deadblizz_sim_tests)
endif()
if(DEADBLIZZ_BUILD_CLIENT)
    deadblizz_configure_warnings(deadblizz_renderer)
    deadblizz_configure_warnings(deadblizz_engine)
    deadblizz_configure_warnings(deadblizz)
endif()
