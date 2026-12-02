# Client performance diagnostics (M6.1)

The client logs a once-per-second summary containing FPS, frame-time min/average/max, update CPU time, ticks completed in the last frame, dropped-tick count, and network transport polls per second. The ImGui debug panel additionally shows the previous frame's CPU durations for Vulkan fence wait, image acquire, command recording and queue present, plus network poll, prediction and reconciliation durations. These are CPU wall-clock measurements; they are not GPU execution time. GPU timestamp queries are not yet exposed, so GPU-time measurement remains unavailable in this implementation.

The rendering metrics are samples from one frame (the previous frame in the UI), not one-second min/average/max distributions. Only the overall frame time currently has a one-second min/average/max aggregate. In particular, a long `vkQueuePresentKHR` duration is direct evidence that the caller was blocked in Present; a short Present time with long command-recording time points elsewhere. The driver/OS may throttle or queue work outside the measured CPU calls, so correlate measurements with GPU utilization and a platform profiler before assigning a root cause.

## Run two local clients

On Linux, build the Release preset and run:

```sh
cmake --preset release
cmake --build --preset release -j
./tools/perf_two_clients.sh
```

The script starts `deadblizz_server` and two clients on UDP port 7777, selecting `immediate` present mode for this comparison. Pass an alternate build directory as the first argument or set `PORT`. On Windows PowerShell, run:

```powershell
cmake --preset release
cmake --build --preset release
.\tools\perf_two_clients.ps1
```

Optionally pass `-BuildDir` and `-Port`. Close the client windows to finish the run. Logs are written beneath `perf-logs/` (ignored by Git): server, client A, and client B each have separate output files. Repeat with the Debug preset and compare results. Do not compare different present modes without recording the selected/active mode shown by the client.

The client supports `--present-mode fifo|mailbox|immediate` (default `fifo`), `--no-validation` (Debug only), and `--unfocused-fps <n>` (default 30; zero disables the self-imposed unfocused cap). MAILBOX/IMMEDIATE are optional surface modes; when unsupported, the swapchain falls back to FIFO and logs a warning. The ImGui combo changes the mode at runtime by recreating the swapchain.

When the client is not focused or is occluded, it skips render submissions until the configured render interval elapses. Simulation and transport polling remain in the main loop and fixed updates retain a 60 Hz target. Since rendering and simulation share one thread, a driver call that blocks inside `vkQueuePresentKHR` also blocks simulation while that call is active; no single-threaded implementation can run simulation concurrently with a blocked Present. This is why the stage timings are important. After a long stall the client executes at most five fixed ticks, counts and logs dropped ticks, discards the accumulator backlog, and requests network prediction resynchronization.

## Validation

In Debug, Vulkan validation is enabled when `VK_LAYER_KHRONOS_validation` is installed. Set `VK_LAYER_VALIDATE_SYNC=1` to request synchronization validation from the installed layer configuration. Check the startup log for validation and synchronization-validation status. `--no-validation` disables validation for a diagnostic comparison; it does not repair validation errors.

## Interpretation and outstanding platform test

The original report of 4–9 FPS on an unfocused Windows client cannot be attributed to Present, validation overhead, or tick catch-up without the client's logs. This repository change has not been executed on the customer's Windows/Radeon RX 570 system, and no such measurements are claimed here. Please run the PowerShell script in both Debug and Release with two adjacent clients, collect `perf-logs/client-a.log`, `client-b.log`, and `server.log`, and share them. In particular, compare Present, fence, acquire, recording and update times between focused and unfocused runs. Windows compositing, driver queueing, power management and overlays can affect unfocused windows independently of engine timings.

## Scope exclusions / future backlog

Window borderless/position controls, a clean-client mode, extra network panel fields (ping/loss/server tick refinements), and any activation-watermark workaround remain future work and are not part of M6.1.
