# Deadblizz Engine architecture

## Targets and module boundaries

- `deadblizz_core`: logging and timing; no window system or renderer dependencies.
- `deadblizz_sim`: headless EnTT ECS simulation, fixed-tick systems, Jolt Physics, player controller,
  transform snapshots and chunk streaming.
- `deadblizz_game_shared`: common components, `InputCommand`, game rules and physics constants used by
  both executables.
- `deadblizz_assets`: CPU-only glTF 2.0 and image loading into mesh, image and material data, plus a
  recursive `.gltf` registry and CPU mesh bounds.
- `deadblizz_platform`: client-only SDL3 window and input implementation.
- `deadblizz_renderer`: client-only Vulkan 1.3 renderer using SDL3 surfaces, Volk, VMA, dynamic
  rendering and synchronization2.
- `deadblizz_editor`: client-only scene authoring UI; depends on sim scene data, assets, platform,
  renderer and Dear ImGui, never the reverse.
- `deadblizz_engine` / `deadblizz`: client-only application, Edit/Play loop, editor integration and
  player-follow camera.
- `deadblizz_server`: console-only dedicated server; links only core, simulation and shared game code.
- `deadblizz_net`: headless `ITransport`, ENet and in-memory/lossy test transports.
- `deadblizz_network_protocol`: versioned little-endian shared wire codec.
- `deadblizz_network_client` / `deadblizz_network_server`: headless prediction/session and authoritative
  server layers; the client library has no SDL or renderer dependency.

The dedicated server must not link SDL3, Vulkan, ImGui, `deadblizz_engine`, platform or renderer targets.
Configure with `-DDEADBLIZZ_BUILD_CLIENT=OFF` to omit the client vcpkg feature and its SDL/Vulkan/ImGui
dependencies. The headless target still links EnTT and Jolt and runs the same simulation as the client.
Client rendering consumes simulation state and is not allowed to advance the simulation.

## Header and dependency rules

Code in `engine/core`, `engine/sim` and `game/shared` MUST NOT include SDL, Vulkan or ImGui headers
(including transitively through project headers). These modules are headless and reusable by the
client and dedicated server. SDL headers are confined to `engine/platform` and the renderer's surface
adapter. Vulkan headers and loader code belong only to `engine/renderer`.

`engine/assets` MUST NOT depend on SDL, Vulkan, ImGui, VMA or renderer types. It uses fastgltf and
stb_image to decode a glTF 2.0 scene into CPU-owned `MeshData`, `ImageData` and `MaterialData`.
`AssetRegistry` recursively discovers relative `.gltf` paths, loads on demand, caches CPU scenes and
computes mesh AABBs without graphics dependencies. The renderer owns all GPU allocation, staging
uploads, image views, mipmaps, samplers, descriptors and per-frame uniform buffers; it caches uploaded
meshes by asset path and consumes CPU structures without moving graphics dependencies back into
`engine/assets`.

The loader handles static glTF 2.0 triangle primitives with positions, normals (generated when absent),
`TEXCOORD_0`, base-color factors and base-color images. Skinning, animation, morph targets/weights,
nonzero base-color texture-coordinate selectors and `KHR_texture_transform` are not implemented; the
loader rejects assets that contain them instead of silently dropping their data.

## Shared simulation, physics and streaming

`World` is a small ownership boundary around `entt::registry`. `Transform`, `PreviousTransform`,
`MeshRef`, `Velocity`, `Collider`, `StaticBody`, `PlayerControlled` and `InputCommand` live in
`game/shared/components.hpp`; `engine/sim/components.hpp` provides compatibility aliases.
`Simulation` is advanced only by a tick-stamped shared `InputCommand`. Commands carry the tick number,
world-space X/Z movement, `aim_yaw`, and button bits. Out-of-order or future commands are rejected.
Neither `engine/sim` nor `game/shared` knows about SDL or client input devices.

`PhysicsWorld` is an implementation detail of `engine/sim`; its public header hides Jolt with PImpl.
For entities with `Collider` and `StaticBody`, it creates/removes Jolt static bodies and reconciles
those bodies with ECS lifetime. The player has a `Collider` and `PlayerControlled`; Jolt
`CharacterVirtual` uses the component's capsule radius and height, accelerates over the ground plane,
slides along collision surfaces and is synchronized back into `Transform`. Gravity is applied explicitly
to the virtual character. The player dimensions, speed, acceleration, gravity, jump speed and slope
limit are constants in `game/shared/game_rules.hpp`.

Physics runs synchronously as part of the 60 Hz simulation tick, with Jolt's single-thread job system;
there is no physics thread by default. The vcpkg overlay builds the pinned Jolt version with
`CROSS_PLATFORM_DETERMINISTIC=ON` (`JPH_CROSS_PLATFORM_DETERMINISTIC`). This improves repeatability,
but deterministic results still depend on identical API call order and build/runtime conditions; it is
not a promise of bit-identical results across every architecture or compiler. Broadphase query ordering
can also differ. CTest therefore replays the same command sequence twice in one process and compares
simulation-state hashes on the current build/platform.

The test scene's ground and crate ECS entities have box colliders. Each active 64 m chunk creates its
own ground and crate entities/bodies; when the chunk unloads, those entities are destroyed and the next
physics reconciliation removes their Jolt bodies. The player capsule is an original procedural glTF
mesh (mesh ID 2) with dimensions matching the shared player constants. The client samples keyboard and
mouse once for each fixed tick, raycasts the camera cursor through the ground plane into `aim_yaw`, and
submits the command. The camera follows the player's interpolated world position; the mouse wheel
zooms by changing camera distance and height together. WASD controls player movement, not camera
translation.

`ChunkManager` uses square 64 m `ChunkCoord` cells, merges multiple interest positions, and applies an
active radius plus a larger hysteresis/retention radius. Its deterministic `last_loaded()` and
`last_unloaded()` lists are delivered to an optional `IChunkLoader`; the headless server may leave the
loader unset.

## Versioned scenes

The `.dbscene` file is versioned JSON decoded and validated in `engine/sim/scene.*`; the codec does not
include or link SDL, Vulkan, ImGui or `engine/editor`. Version 1 stores a stable nonzero `uint64` entity
ID (separate from EnTT handles), name, transform, path-based `MeshRef`, collider, `StaticBody`,
`PlayerControlled` and directional-light parameters. Unknown versions/components, malformed IDs,
invalid values and unsafe asset paths are rejected with an error rather than crashing. Applying a scene
rebuilds the ECS world while preserving stable IDs.

`SceneHistory` stores bounded before/after document snapshots (default 256, minimum capacity 100) for
Undo/Redo. The client editor owns file operations and authoring UI. Edit mode does not advance the
simulation; Play runs the same fixed-tick `Simulation`, and Stop restores the captured authored-scene
snapshot so runtime changes are not saved. CPU picking uses registry mesh bounds and transform math;
the renderer continues to own GPU uploads and drawing.

`deadblizz_server --scene <path>` loads the same `.dbscene`, applies it to the headless simulation and
performs a bootstrap tick so Jolt creates the scene's physics bodies. `--validate-only` exits after
loading and reports the entity count. Neither scene codec nor server links the editor or client targets.

## Networking (M6)

`engine/net` owns `ITransport` and its ENet implementation. Reliable delivery is used for Hello,
Welcome, scene chunks and Disconnect; unreliable sequenced delivery carries input bundles and snapshots.
The protocol is explicitly serialized in little-endian order, versioned, and capped at 1200 bytes. Input
bundles repeat up to three recent tick-stamped `InputCommand`s. Snapshot positions use 64 m chunk
coordinates with centimetre local coordinates, yaw uses 16-bit quantization, and snapshots may be split
into parts under the packet limit. The server sends a validated `.dbscene` document in reliable chunks
(maximum transfer size 1 MiB); referenced glTF assets are not downloaded and must already be installed
on the client.

`NetworkServer` owns authoritative sessions, validates inputs and disconnects peers after five seconds
without traffic. It consumes inputs in tick order with a three-tick lead buffer and sends snapshots every
three 60 Hz simulation ticks (20 Hz). Per-peer interest uses `ChunkManager` and a default radius of
three chunks; dynamic entities are addressed by `uint32` network IDs and static entities by their stable
`.dbscene` IDs. Disconnect cleanup removes the associated player and Jolt character.

`NetworkClient` predicts its local character, bundles unacknowledged input commands, and reconciles from
server acknowledgements by restoring authoritative physics state and replaying later commands. Small
corrections are eased over time. Remote snapshot history is rendered six simulation ticks behind and
velocity extrapolation is capped at 100 ms. The client estimates RTT and server/client tick offset from
input acknowledgements and snapshots. It applies the received scene before becoming ready. The client
editor disables scene mutation and Play controls while connected. Scene metadata transfer is not a
general asset download service.
See `docs/NETWORK.md` for the wire message table, launch instructions and test scope.

## Vulkan renderer

`deadblizz_renderer` owns the Vulkan instance, optional Debug validation messenger, SDL surface,
selected device, queues, VMA allocator, FIFO swapchain, material pipeline, GPU scene resources and
two frames-in-flight contexts. Vertex/index data is uploaded from host-visible staging buffers into
GPU-local buffers. Base-color images are uploaded as sampled Vulkan images with generated mip levels
when the format supports blitting; anisotropic filtering is enabled when the selected device supports
it. Each swapchain image has a D32_SFLOAT depth attachment, recreated with the swapchain.

The scene uses Vulkan 1.3 dynamic rendering (no `VkRenderPass` or `VkFramebuffer`) and
synchronization2. The public `Renderer` facade delegates to `SceneRenderer`; `ImGuiLayer` owns the
debug overlay and `CameraController` owns client-only player-follow and wheel zoom. One material
pipeline samples base-color textures and applies a directional Lambert term plus ambient light. The M4
shadow path renders a depth-only directional pass into one 2048×2048 `D32_SFLOAT` sampled depth map,
fits an orthographic light volume to the camera-visible region, stabilizes it to shadow texels, and
applies PCF with adjustable bias/normal offset. The renderer receives only the native SDL window handle
and does not depend on `Application` or `Input`. Shader SPIR-V and scene assets are resolved from paths
next to the client executable, not from the current working directory.

Dear ImGui is initialized only by the client renderer with the SDL3 and Vulkan backends. It draws a
debug overlay using dynamic rendering, without docking or multi-viewport mode. SDL3 client support is
configured for both X11 and Wayland on Linux.

## Simulation timing and tests

`db::sim::TICK_RATE` is 60 Hz and `FIXED_DELTA_TIME` is its fixed step. The client accumulates
wall-clock frame time, builds one `InputCommand` per fixed update, and calls `render(alpha)` once per
frame with `alpha = accumulator / FIXED_DELTA_TIME` for interpolation. The player uses the same
`PreviousTransform` snapshot/interpolation mechanism as other rendered entities. The server advances
the same `Simulation` on a steady-clock schedule, supplies a deterministic scripted bot command and
logs player position once per second. It remains headless and has no SDL/Vulkan/ImGui dependency.

`DEADBLIZZ_BUILD_TESTS` adds Catch2/CTest coverage for repeated command-stream state hashes in one
process, crate collision, chunk unload removing static physics bodies, transform interpolation and
chunk hysteresis/load-unload behavior. Scene tests cover JSON round-trip and canonical hash, stable IDs,
malformed/version errors, 120 Undo/Redo steps, Play/Stop restoration and server loading of the test
scene. Client tests cover asset discovery, lazy glTF loading/cache reuse and CPU bounds.
