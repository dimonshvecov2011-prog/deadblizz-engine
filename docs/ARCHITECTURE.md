# Deadblizz Engine architecture

## Targets and module boundaries

- `deadblizz_core`: logging and timing; no window system or renderer dependencies.
- `deadblizz_sim`: shared deterministic simulation, advanced only through fixed ticks.
- `deadblizz_game_shared`: common game constants and rules used by both executables.
- `deadblizz_renderer`: client-only Vulkan 1.3 renderer using SDL3 surfaces, Volk, VMA,
  dynamic rendering and synchronization2.
- `deadblizz_engine` / `deadblizz`: client-only application, SDL3 platform and renderer.
- `deadblizz_server`: console-only dedicated server; links only core, simulation and shared game code.
- `engine/net`: reserved for the future transport/session layer.

The dedicated server must not link `SDL3`, Vulkan, `deadblizz_engine`, platform or renderer targets.
Configure with `-DDEADBLIZZ_BUILD_CLIENT=OFF` to omit the client vcpkg feature and its graphical
dependencies entirely. Client rendering consumes simulation state and is not allowed to advance the
simulation.

## Header dependency rule

Code in `engine/core`, `engine/sim` and `game/shared` MUST NOT include SDL, Vulkan or ImGui headers
(including transitively through project headers). These modules are headless and reusable by the
client and dedicated server. SDL headers are confined to `engine/platform` and the renderer's surface
adapter. Vulkan headers and loader code belong only to `engine/renderer`.

## Vulkan renderer

`deadblizz_renderer` owns the Vulkan instance, optional Debug validation messenger, surface, selected
device, queues, VMA allocator, FIFO swapchain, graphics pipeline and two frames-in-flight resources.
The swapchain images are rendered through Vulkan 1.3 dynamic rendering; image and queue synchronization
uses synchronization2. The renderer receives only the native SDL window handle and does not depend on
`Application` or `Input`. GLSL shaders are compiled to SPIR-V by `glslc` and placed beside the client
executable.

## Simulation timing

`db::sim::TICK_RATE` is 60 Hz and `FIXED_DELTA_TIME` is its fixed step. The client accumulates wall-clock frame time, performs zero or more fixed simulation updates, and calls `render(alpha)` once per frame with `alpha = accumulator / FIXED_DELTA_TIME` for interpolation. The server advances the same `Simulation` on a steady-clock 60 Hz schedule and logs its tick count once per second.
