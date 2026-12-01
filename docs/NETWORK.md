# Deadblizz networking (M6)

## Overview

The dedicated server is authoritative. It advances the shared 60 Hz simulation, applies validated player input, and sends snapshots every three simulation ticks (20 Hz). A client predicts its own movement locally, bundles up to the last three input commands for unreliable transmission, and reconciles against server acknowledgements. Remote entities keep a snapshot history and are rendered two snapshot intervals behind (six simulation ticks, about 100 ms); when history runs out, velocity extrapolation is capped at 100 ms. Small local corrections are eased over 100 ms; larger corrections reset the local physics state before unacknowledged inputs are replayed.

`NetworkClient` owns prediction, reconciliation, remote snapshot history and the render interpolation state. The simulation and physics APIs remain headless. `NetworkServer` owns sessions, input queues, timeouts and interest filtering. Both use stable `uint32` network IDs for replicated entities, while static scene entities retain their stable `.dbscene` `uint64` IDs. No ECS/EnTT handles are transmitted.

## Transport and wire protocol

`engine/net` defines `ITransport`, `EnetTransport`, `InMemoryTransport` and `LossyTransport`. ENet uses reliable delivery for handshake and disconnect messages and unreliable sequenced delivery for inputs and snapshots. The test transports exercise protocol/session logic without sockets; the localhost smoke uses real ENet.

Packets are serialized explicitly in little-endian order and carry the `DBN` magic, protocol version 1 and a message type. The codec never serializes C++ structs or relies on host endianness. It rejects malformed/truncated packets, unknown types or versions, invalid UTF-8, unsupported flag bits, non-finite/out-of-range values, and trailing bytes. Encoded and received packets are limited to 1200 bytes. Snapshot positions use 64 m chunk coordinates plus centimetre local coordinates; yaw is quantized to 16 bits and input movement axes to signed 16-bit values.

| Message | Delivery | Purpose |
| --- | --- | --- |
| `Hello` | Reliable | Protocol version and player name. |
| `Welcome` | Reliable | Assigned player network ID, server tick, scene filename and transfer metadata. |
| `SceneChunk` | Reliable | Fragment of the validated authoritative `.dbscene` document. |
| `Input` | Unreliable sequenced | One to three tick-stamped input commands, repeating recent commands to tolerate loss. |
| `Snapshot` | Unreliable sequenced | Server tick, latest acknowledged input, entities, multipart metadata and removals. |
| `Disconnect` | Reliable | Reason and bounded diagnostic message. |

The server sends the scene document as reliable chunks of at most 1024 bytes after `Welcome`. A client validates the declared transfer size (maximum 1 MiB), reassembles and hashes the payload, parses the `.dbscene` document, and applies it before becoming ready or sending input. This carries scene entities, transforms, components and stable IDs; it does not download glTF meshes or textures, which must already exist in the client's asset directory. Snapshots are split into parts so each datagram stays within the protocol size cap. Dynamic entities use network IDs; static scene entities use stable IDs. Removed IDs signal departure from the recipient's interest set or entity destruction.

## Server timing, validation and interest

Run `deadblizz_server` with `--scene <path> --port <n> --max-players <n>`. The server advances the same 60 Hz `Simulation` used by the client and emits a snapshot every third tick. Input commands are queued in tick order with a three-tick lead buffer. Repeated bundled commands are ignored once consumed. The server rejects commands with invalid numbers, axis/yaw bounds, button bits, duplicate/out-of-order ticks or ticks too far in the future; five protocol violations disconnect the peer. A peer with no received traffic for five seconds is timed out, and its player entity/physics body is removed.

Interest filtering uses `ChunkManager` with a default radius of three 64 m chunks around each player. The server tracks previously visible network and static IDs and includes newly entering entities and explicit removals when the visible set changes. This is a simple chunk-radius filter, not a bandwidth-optimized delta-compression system.

## Client prediction and remote rendering

Connect with `deadblizz --connect host:port --name <player>`. IPv6 endpoints use bracket notation, for example `[::1]:7777`. While connected, the editor's scene mutation and Play transitions are disabled. The client waits for the validated server scene before becoming ready, applies each local command immediately, retains unacknowledged commands, and on an authoritative snapshot restores position, velocity and grounded state through the headless `PhysicsWorld` API before replaying commands later than the acknowledgement. It estimates server tick progression from snapshots and an RTT-derived half-trip adjustment, maintains a smoothed server/client tick offset, and displays ping, rates, snapshot loss, local/server ticks, tick offset, correction count and interest count in the client network diagnostics UI.

`--sim-latency-ms <n>` and `--sim-loss-percent <n>` wrap the client's ENet transport in `LossyTransport` for local testing. The current command-line simulator configures fixed delay (half the requested latency) on each client transport and packet loss; it does not provide jitter, duplication or reordering through CLI flags. Those additional conditions are available in the `LossyTransportConfig` used by tests. These controls do not replace testing over an actual network.

## Build and test

The regular CMake/CTest build includes protocol and transport unit tests, headless authoritative server tests, a two-client in-memory integration test (clients begin without the authored scene), and a localhost ENet smoke test with two headless bots. The 30-second smoke checks that both clients become ready, each observes the other, and each predicted position remains within one metre of its latest authoritative snapshot. The CMake server-only configuration disables the client feature and avoids SDL3, Vulkan, ImGui, renderer, editor and shader compiler dependencies:

```sh
cmake -S . -B build/server-only -DCMAKE_BUILD_TYPE=Release \
  -DDEADBLIZZ_BUILD_CLIENT=OFF -DVCPKG_OVERLAY_PORTS=cmake/vcpkg-overlays
cmake --build build/server-only --target deadblizz_server deadblizz_network_tests deadblizz_net_bot --parallel
ctest --test-dir build/server-only --output-on-failure
```

A manual localhost session can be started in two terminals:

```sh
./build/debug/deadblizz_server --scene assets/scenes/test.dbscene --port 7777 --max-players 16
./build/debug/deadblizz --connect 127.0.0.1:7777 --name Alice
./build/debug/deadblizz --connect 127.0.0.1:7777 --name Bob
```

A degraded-link client can be launched with, for example, `--sim-latency-ms 100 --sim-loss-percent 5`. The automated smoke runs without impairment. The deterministic headless test uses the 100 ms latency / 5% loss profile and checks prediction convergence and remote-position step size; this is not a rendered-client or GPU test.

## Scope and limitations

M6 does not implement combat, damage, AI, loot/inventory, accounts, encryption, delta compression, multiple servers or NAT traversal. Scene transfer sends only a validated `.dbscene` document (maximum 1 MiB); it is not an asset download service, and clients must already have referenced meshes and textures. The implementation uses unreliable sequenced snapshots rather than a durable snapshot history. Windows CI and real-GPU graphical session testing must be confirmed from the corresponding Actions run and a Windows client session.
