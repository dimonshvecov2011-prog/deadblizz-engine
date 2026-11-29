# Deadblizz Engine architecture

## Targets and module boundaries

- `deadblizz_core`: logging and timing; no window system or renderer dependencies.
- `deadblizz_sim`: shared deterministic simulation, advanced only through fixed ticks.
- `deadblizz_game_shared`: common game constants and rules used by both executables.
- `deadblizz_engine` / `deadblizz`: client-only application, SDL3 platform and future renderer.
- `deadblizz_server`: console-only dedicated server; links only core, simulation and shared game code.
- `engine/net`: reserved for the future transport/session layer.

The dedicated server must not link `SDL3`, `deadblizz_engine`, platform or renderer targets. Client rendering consumes simulation state and is not allowed to advance the simulation.

## Header dependency rule

Code in `engine/core`, `engine/sim` and `game/shared` MUST NOT include SDL, Vulkan or ImGui headers (including transitively through project headers). These modules are headless and reusable by the client and dedicated server. SDL and future graphics/UI dependencies belong only to client/platform/renderer code.

## Simulation timing

`db::sim::TICK_RATE` is 60 Hz and `FIXED_DELTA_TIME` is its fixed step. The client accumulates wall-clock frame time, performs zero or more fixed simulation updates, and calls `render(alpha)` once per frame with `alpha = accumulator / FIXED_DELTA_TIME` for interpolation. The server advances the same `Simulation` on a steady-clock 60 Hz schedule and logs its tick count once per second.
