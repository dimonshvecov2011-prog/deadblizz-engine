# Deadblizz Engine architecture

## Targets and module boundaries

- `deadblizz_core`: logging and timing; no window system or renderer dependencies.
- `deadblizz_sim`: shared deterministic simulation, advanced only through fixed ticks.
- `deadblizz_game_shared`: common game constants and rules used by both executables.
- `deadblizz_assets`: CPU-only glTF 2.0 and image loading into mesh, image and material data.
- `deadblizz_renderer`: client-only Vulkan 1.3 renderer using SDL3 surfaces, Volk, VMA,
  dynamic rendering and synchronization2.
- `deadblizz_engine` / `deadblizz`: client-only application, SDL3 platform, camera input and renderer.
- `deadblizz_server`: console-only dedicated server; links only core, simulation and shared game code.
- `engine/net`: reserved for the future transport/session layer.

The dedicated server must not link SDL3, Vulkan, ImGui, `deadblizz_engine`, platform or renderer targets.
Configure with `-DDEADBLIZZ_BUILD_CLIENT=OFF` to omit the client vcpkg feature and its SDL/Vulkan/ImGui
dependencies; the independent `assets` feature remains enabled so CPU-only glTF loading can be built
without graphics libraries. Client rendering consumes simulation state and is not allowed to advance
the simulation.

## Header and dependency rules

Code in `engine/core`, `engine/sim` and `game/shared` MUST NOT include SDL, Vulkan or ImGui headers
(including transitively through project headers). These modules are headless and reusable by the
client and dedicated server. SDL headers are confined to `engine/platform` and the renderer's surface
adapter. Vulkan headers and loader code belong only to `engine/renderer`.

`engine/assets` MUST NOT depend on SDL, Vulkan, ImGui, VMA or renderer types. It uses fastgltf and
stb_image to decode a glTF 2.0 scene into CPU-owned `MeshData`, `ImageData` and `MaterialData`.
It is suitable for future non-rendering consumers such as server-side asset inspection. The
renderer owns all GPU allocation, staging uploads, image views, mipmaps, samplers, descriptors and
per-frame uniform buffers; it consumes the CPU structures but does not move graphics dependencies
back into `engine/assets`.

M3 loads static glTF 2.0 triangle primitives with positions, normals (generated when absent),
`TEXCOORD_0`, base-color factors and base-color images. Skinning, animation, morph targets/weights,
nonzero base-color texture-coordinate selectors and `KHR_texture_transform` are not implemented;
the loader rejects assets that contain them instead of silently dropping their data.

## Vulkan renderer

`deadblizz_renderer` owns the Vulkan instance, optional Debug validation messenger, SDL surface,
selected device, queues, VMA allocator, FIFO swapchain, material pipeline, GPU scene resources and
two frames-in-flight contexts. Vertex/index data is uploaded from host-visible staging buffers into
GPU-local buffers. Base-color images are uploaded as sampled Vulkan images with generated mip levels
when the format supports blitting; anisotropic filtering is enabled when the selected device supports
it. Each swapchain image has a D32_SFLOAT depth attachment, recreated with the swapchain.

The scene uses Vulkan 1.3 dynamic rendering (no `VkRenderPass` or `VkFramebuffer`) and
synchronization2. A single material pipeline samples base-color textures and applies a directional
Lambert term plus ambient light; shadows and PBR are out of scope for this stage. The renderer
receives only the native SDL window handle and does not depend on `Application` or `Input`. Shader
SPIR-V and scene assets are resolved from paths next to the client executable, not from the current
working directory.

Dear ImGui is initialized only by the client renderer with the SDL3 and Vulkan backends. It draws a
debug overlay using dynamic rendering, without docking or multi-viewport mode. Camera movement
(WASD and mouse wheel) belongs to client `Application` logic and must not be put in `engine/sim`.
On Linux the SDL3 client is configured with both X11 and Wayland support.

## Simulation timing

`db::sim::TICK_RATE` is 60 Hz and `FIXED_DELTA_TIME` is its fixed step. The client accumulates
wall-clock frame time, performs zero or more fixed simulation updates, and calls `render(alpha)` once
per frame with `alpha = accumulator / FIXED_DELTA_TIME` for interpolation. The server advances the
same `Simulation` on a steady-clock 60 Hz schedule and logs its tick count once per second.
