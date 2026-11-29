# ImGui Vulkan/Volk overlay

This overlay tracks the repository's pinned vcpkg ImGui port and changes only the Vulkan-binding build configuration. The upstream backend otherwise compiles calls such as `vkGetDeviceProcAddr` as loader function symbols; Deadblizz uses Volk's function-pointer dispatch, which defines those names as data symbols. Mixing the two ABIs can call Volk's unloaded fallback stub during ImGui dynamic-rendering initialization.

The overlay links the `volk` package and compiles the backend with `IMGUI_IMPL_VULKAN_USE_VOLK`, so ImGui and the renderer share the same loaded Volk dispatch. The main manifest already supplies Volk; the overlay manifest also declares it as a dependency of `vulkan-binding` to make port build ordering explicit. The Debug and Release CMake presets select this directory automatically. When updating the pinned ImGui port, refresh the copied upstream port files while retaining this CMake change.
