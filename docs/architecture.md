# Architecture notes

This repository is the M0–M1 foundation. `deadblizz_engine` owns the core timer and logger, SDL3 platform window/input, and the application lifecycle. The renderer directory is intentionally empty until the Vulkan milestone; no graphics API is initialized in this stage.
