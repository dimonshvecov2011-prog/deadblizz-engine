# Deadblizz Engine architecture

## Targets and module boundaries

- `deadblizz_core`: logging and timing; no window system or renderer dependencies.
- `deadblizz_sim`: shared deterministic EnTT ECS simulation, advanced only through fixed ticks;
  owns `World`, transform snapshots, systems and chunk streaming.
- `deadblizz_game_shared`: common game constants and rules used by both executables.
- `deadblizz_assets`: CPU-only glTF 2.0 and image loading into mesh, image and material data.
- `deadblizz_renderer`: client-only Vulkan 1.3 renderer using SDL3 surfaces, Volk, VMA,
  dynamic rendering and synchronization2.
- `deadblizz_engine` / `deadblizz`: client-only application, SDL3 platform, camera input, glTF test chunk loader and renderer.
- `deadblizz_server`: console-only dedicated server; links only core, simulation and shared game code.
- `engine/net`: reserved for the future transport/session layer.

The dedicated server must not link SDL3, Vulkan, ImGui, `deadblizz_engine`, platform or renderer targets.
Configure with `-DDEADBLIZZ_BUILD_CLIENT=OFF` to omit the client vcpkg feature and its SDL/Vulkan/ImGui
dependencies. The headless target still links EnTT and can run the same simulation as the client.
Client rendering consumes simulation state and is not allowed to advance the simulation.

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

## Shared simulation and streaming

`World` is a small ownership boundary around `entt::registry`. Graphics-independent components
`Transform`, `PreviousTransform`, `MeshRef` and `Velocity` live in `game/shared/components.hpp`;
`engine/sim/components.hpp` provides compatibility aliases. `Simulation::tick()` runs a fixed order:
snapshot current transforms, integrate velocity, apply the deterministic demo trajectory, update chunk
interest from all entity positions, then advance the tick index. The client passes
`alpha = accumulator / FIXED_DELTA_TIME` to its render path and uses `interpolate(previous, current, alpha)`;
the server never includes a renderer.

`ChunkManager` uses square 64 m `ChunkCoord` cells, merges multiple interest positions, and applies an
active radius plus a larger hysteresis/retention radius. Its deterministic `last_loaded()` and
`last_unloaded()` lists are delivered to an optional `IChunkLoader`, allowing client assets and server
simulation data to use different loaders without changing the simulation. The M4 client adapter reads
the M3 glTF scene as its test template; the headless server can leave the loader unset or register a
server-specific implementation.

## Vulkan renderer

`deadblizz_renderer` owns the Vulkan instance, optional Debug validation messenger, SDL surface,
selected device, queues, VMA allocator, FIFO swapchain, material pipeline, GPU scene resources and
two frames-in-flight contexts. Vertex/index data is uploaded from host-visible staging buffers into
GPU-local buffers. Base-color images are uploaded as sampled Vulkan images with generated mip levels
when the format supports blitting; anisotropic filtering is enabled when the selected device supports
it. Each swapchain image has a D32_SFLOAT depth attachment, recreated with the swapchain.

The scene uses Vulkan 1.3 dynamic rendering (no `VkRenderPass` or `VkFramebuffer`) and
synchronization2. The public `Renderer` facade delegates to `SceneRenderer`; `ImGuiLayer` owns the
debug overlay and `CameraController` owns only client-side input-to-camera movement. One material
pipeline samples base-color textures and applies a directional Lambert term plus ambient light. The M4
shadow path renders a depth-only directional pass into one 2048×2048 `D32_SFLOAT` sampled depth map,
fits an orthographic light volume to the camera-visible region, stabilizes it to shadow texels, and
applies PCF with adjustable bias/normal offset. The renderer receives only the native SDL window handle
and does not depend on `Application` or `Input`. Shader SPIR-V and scene assets are resolved from paths
next to the client executable, not from the current working directory.

Dear ImGui is initialized only by the client renderer with the SDL3 and Vulkan backends. It draws a
debug overlay using dynamic rendering, without docking or multi-viewport mode. Camera movement
(WASD and mouse wheel) belongs to the client-side `CameraController` and must not be put in `engine/sim`.
On Linux the SDL3 client is configured with both X11 and Wayland support.

## Simulation timing

`db::sim::TICK_RATE` is 60 Hz and `FIXED_DELTA_TIME` is its fixed step. The client accumulates
wall-clock frame time, performs zero or more fixed simulation updates, and calls `render(alpha)` once
per frame with `alpha = accumulator / FIXED_DELTA_TIME` for interpolation. The server advances the
same `Simulation` on a steady-clock 60 Hz schedule and logs its tick count, ECS entity count and
active chunk count once per second. `DEADBLIZZ_BUILD_TESTS` adds Catch2/CTest tests for determinism,
chunk hysteresis and interpolation.
