# NXT Engine

> A modern, data-oriented rendering engine built for learning and experimentation.

[![C++20](https://img.shields.io/badge/C%2B%2B-20-blue.svg)](https://en.cppreference.com/w/cpp/20)
[![CMake](https://img.shields.io/badge/CMake-3.25+-green.svg)](https://cmake.org/)
[![Vulkan](https://img.shields.io/badge/Vulkan-1.3-red.svg)](https://www.vulkan.org/)
[![License](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
[![Platform](https://img.shields.io/badge/Platform-Linux%20%7C%20Windows-lightgrey.svg)]()

---

## Table of Contents

- [Overview](#overview)
- [Architecture](#architecture)
  - [Core Subsystems](#core-subsystems)
- [Features](#features)
  - [3D Scene & Assets](#3d-scene--assets)
  - [Render Graph](#render-graph)
  - [Environment](#environment)
  - [App Common Library](#app-common-library)
  - [Job System](#job-system)
  - [Parallel Culling](#parallel-culling)
  - [Concurrency Verification](#concurrency-verification)
- [Building](#building)
  - [Requirements](#requirements)
  - [Quick Start (Linux / WSL2)](#quick-start-linux--wsl2)
  - [ThreadSanitizer (WSL2 / Linux)](#threadsanitizer-wsl2--linux)
  - [Windows (MSVC)](#windows-msvc)
  - [Build Presets](#build-presets)
- [Sandbox Options](#sandbox-options)
  - [Example: Baseline Measurement](#example-baseline-measurement)
- [Documentation](#documentation)
- [Project Structure](#project-structure)
- [Testing](#testing)
  - [Test Labels](#test-labels)
  - [Continuous Integration](#continuous-integration)
- [Benchmarks](#benchmarks)
- [Contributing](#contributing)
- [License](#license)
- [Status](#status)

---

## Overview

NXT Engine is a **CPU-first** rendering engine written in modern C++20. It focuses on:

- **Explicit concurrency** — Thread pool, job system, and parallel algorithms built from scratch
- **Data-oriented design** — Cache-friendly layouts, minimal allocations, predictable memory patterns
- **Vulkan 1.3** — Low-level graphics with validation layers, synchronization primitives
- **Instrumentation** — Frame profiling (p50/p95), structured logging, deterministic testing

The engine is developed in phases. Phases 0–2 are complete: Vulkan foundation, CPU runtime and job system, glTF scene loading, textures, and asynchronous scene lifetime. Phase 3 is complete through 3-D (3D camera, projection, transforms, depth, and culling), with 3-E1 free-fly controls implemented and 3-E2 regression work planned. Phase 4-A is complete (render graph, transient resources, multipass proof, procedural sky/grid environment, and shared app library); materials and lighting (4-B) are next.

---

## Architecture

```mermaid
flowchart TB
    subgraph Engine["Engine"]
        direction TB

        subgraph Init["Initialization"]
            Window["Window\n(Win32/Wayland)"]
            Instance["Instance\n(Vulkan entry)"]
            Surface["Surface\n(window ↔ GPU)"]
            Device["Device\n(logical GPU)"]
            Swapchain["Swapchain\n(present images)"]
        end

        subgraph JobSystem["Scheduler (Job System)"]
            direction LR
            Scheduler["Scheduler\n(round-robin · waitIdle · parallelFor)"]

            subgraph Workers["Worker Pool"]
                direction TB
                W0["Worker 0\nSPSC Queue (64)"]
                W1["Worker 1\nSPSC Queue (64)"]
                W2["Worker 2\nSPSC Queue (64)"]
                WN["Worker N\nSPSC Queue (64)"]
            end

            JobCounter["JobCounter\n(atomic + mutex/condvar)"]
        end

        subgraph Runtime["Per-Frame Runtime"]
            direction TB
            Renderer["Renderer\nCull · RenderGraph · Record"]
            FrameLoop["FrameLoop\nacquire → record → submit → present"]
        end

        StdThreadSource["StdThreadSource\n(std::thread factory)"]
        ThreadSource["ThreadSource\n(abstraction)"]
    end

    %% Initialization flow
    Window --> Instance
    Instance --> Surface
    Surface --> Device
    Device --> Swapchain

    %% Job system setup
    StdThreadSource --> ThreadSource
    ThreadSource --> Scheduler
    Scheduler --> Workers
    Scheduler --> JobCounter

    %% Per-frame connections
    Scheduler -.->|"submit / waitIdle"| Renderer
    Scheduler -.->|"submit / waitIdle"| FrameLoop
    Renderer -->|"Cull()\nparallelFor"| Scheduler
    Renderer -->|"DrawList"| FrameLoop
    FrameLoop -->|"acquire/present"| Swapchain

    %% Styling
    classDef init fill:#e3f2fd,stroke:#1565c0,stroke-width:2px
    classDef job fill:#fff3e0,stroke:#ef6c00,stroke-width:2px
    classDef runtime fill:#e8f5e9,stroke:#2e7d32,stroke-width:2px
    classDef worker fill:#fff8e1,stroke:#f9a825,stroke-width:1px

    class Window,Instance,Surface,Device,Swapchain init
    class Scheduler,JobCounter,ThreadSource,StdThreadSource job
    class Renderer,FrameLoop runtime
    class W0,W1,W2,WN worker
```

### Core Subsystems

| Module           | Purpose                                  | Key Types                                                    |
| ---------------- | ---------------------------------------- | ------------------------------------------------------------ |
| `nxt_core`       | Diagnostics, memory, concurrency, time   | `LogManager`, `Arena`, `Scheduler`, `Profiler`               |
| `nxt_math`       | Linear algebra, geometry, culling        | `Vec3`, `Mat4`, `Frustum`, `AABB`                            |
| `nxt_platform`   | Window and input abstraction (Win32/Wayland) | `Window`, `EventLoop`, `InputDevice`                    |
| `nxt_graphics`   | RHI + Vulkan backend                     | `Device`, `Swapchain`, `CommandEncoder`                      |
| `nxt_renderer`   | Scene rendering, graph, passes, camera   | `Renderer`, `RenderGraph`, `TransientPool`, `ScenePass`, `EnvironmentPass` |
| `nxt_engine`     | Composition, frame orchestration         | `Engine`, `FrameLoop`, `EngineDesc`, `RenderFeatures`        |
| `nxt_assets`     | glTF loading, textures, async resources  | `AssetManager`, `GltfLoader`, `AsyncAssetLoader`             |
| `nxt_app_common` | Shared application utilities             | CLI parser, logging, shader loader, texture/frame capture    |

---

## Features

### 3D Scene & Assets

- **glTF loading** — mesh and texture loading with contract validation and `baseColorFactor` fallback
- **Async asset pipeline** — frame-budgeted GPU uploads, placeholder handles, and delayed resource destruction
- **3D camera** — free-fly controls with WASD, right/middle-drag look and pan, wheel dolly, click picking, and speed/sensitivity options
- **Projection and depth** — perspective/orthographic projection, world transforms, depth buffer, and frustum culling

### Render Graph

- **Declarative passes** — explicit reads/writes, usages, and callbacks with deterministic topological compilation
- **Validation** — cycles, missing producers, and duplicate writes are rejected as explicit errors
- **Transient resources** — frame-local pool with lifetime-based reuse and usage-derived layout barriers
- **Multipass proof** — scene rendered to a transient offscreen image, then copied to the swapchain (`--multipass on`)
- **Graph stats** — pass count, barrier count, transient bytes, and compiled pass order in frame logs

### Environment

- **Procedural sky** — fullscreen sky pass reconstructed from inverse view-projection; no HDR/IBL yet
- **Infinite grid** — shader-drawn ground grid with minor/major lines, distance fade, X/Z axis colors, and origin marker
- **Presets** — `dark`, `neutral`, and `scientific` sky/grid color schemes
- **Runtime controls** — `F1` grid, `F2` skybox, `F3` preset cycle, `Home` scene framing, `R` reset camera and speed

### App Common Library

- **`nxt_app_common`** — logging, shader loader, capture, and CLI parser shared by applications
- **CMake helper** — reusable shader compilation/copy rules for new apps
- **Sandbox layout** — entry point split into app runner, camera setup, engine factory, and options

### Job System

- **SPSC queue** — Lock-free, cache-line padded, fixed capacity
- **Worker threads** — Dedicated queue per worker, `atomic::wait` signaling
- **Scheduler** — Round-robin submission, single `JobCounter` per batch, owner-thread enforcement
- **parallelFor** — Range splitting (`workers × 4` chunks), remainder distribution, order-preserving merge

### Parallel Culling

- World split into contiguous chunks (`min(objects, workers × 4)`)
- Each worker writes to cache-line-aligned `DrawListChunk` (64-byte aligned)
- Chunks merged in submission order → draw order = world order
- Slot reuse across frames — no reallocation after first frame

### Concurrency Verification

- **Deterministic tests** — `FakeThreadSource`, no threads, exact scheduling
- **100-round stress** — Real threads, variable workloads, FIFO order, capacity sweeps
- **ThreadSanitizer** — `gcc-tsan` preset, 0 data races in `nxt::` code
- **Test labels** — `default` (fast, no setarch) vs `stress,tsan` (requires `setarch -R`)

---

## Building

### Requirements

- CMake 3.25+
- C++20 compiler (GCC 13+, Clang 16+, MSVC 19.40+)
- Vulkan SDK 1.3+
- Wayland protocols / libdecor (Linux)
- Python 3 (shader compilation)

### Quick Start (Linux / WSL2)

```bash
# Configure (Debug + tests)
cmake --preset gcc

# Build
cmake --build --preset gcc-debug

# Run tests
ctest --preset gcc

# Run sandbox (100k objects, culling on, 4 workers)
./build/gcc/apps/sandbox/sandbox --objects 100000 --culling on --workers 4 --log-level info
```

### ThreadSanitizer (WSL2 / Linux)

```bash
# Configure TSan build
cmake --preset gcc-tsan
cmake --build --preset gcc-tsan

# Run with ASLR disabled (required on WSL2)
./tools/linux/tsan_test_runner.sh ctest --preset gcc-tsan

# Or manually
setarch "$(uname -m)" -R ctest --preset gcc-tsan
```

### Windows (MSVC)

```powershell
# Configure
cmake --preset msvc
cmake --build --preset msvc-debug

# Run tests
ctest --preset msvc

# Benchmark build (RelWithDebInfo)
cmake --preset msvc-bench
cmake --build --preset msvc-bench
```

### Build Presets

| Preset        | Config         | Tests | Sanitizer | Purpose             |
| ------------- | -------------- | ----- | --------- | ------------------- |
| `gcc`         | Debug          | ✅    | ❌        | Development         |
| `gcc-release` | RelWithDebInfo | ✅    | ❌        | Performance testing |
| `gcc-tsan`    | Debug          | ✅    | ✅        | Data race detection |
| `gcc-bench`   | RelWithDebInfo | ❌    | ❌        | Benchmarks          |
| `msvc`        | Debug          | ✅    | ❌        | Windows dev         |
| `msvc-bench`  | RelWithDebInfo | ❌    | ❌        | Windows benchmarks  |

---

## Sandbox Options

```bash
./sandbox [options]

Options:
  --objects N           Object count (default: 100000)
  --culling on|off      Enable frustum culling (default: on)
  --workers N           Worker threads (0 = auto, default: 0)
  --present MODE        fifo | mailbox | immediate (default: fifo)
  --log-level LEVEL     trace | debug | info | warn | error | fatal
  --profiler on|off     Enable CPU scope profiling (default: on)
  --benchmark           Fixed frames, one report, auto exit
  --frames N            Benchmark frames to measure (default: 600)
  --warmup N            Frames to discard before measuring (default: 60)
  --content DIR         Content root for glTF and image paths (default: content)
  --mesh PATH           glTF scene to render (repeatable)
  --texture PATH        Base color glTF texture paired with --mesh by index
  --scene KIND          demo | mesh | objects
  --camera-eye X Y Z    Absolute camera position
  --camera-target X Y Z Camera look-at point (default: 0 0 0)
  --camera-up X Y Z     Camera up vector (default: 0 1 0)
  --camera-speed X      WASD speed in world units/second (default: 3)
  --camera-sensitivity X Mouse look sensitivity in radians/pixel (default: 0.003)
  --view 2d|3d          Orthographic (2d) / perspective (3d) projection (default: 3d)
  --upload-bytes N      Per-frame GPU upload budget, 0 = default 16 MiB
  --report-json PATH    Full benchmark report JSON (requires --benchmark)
  --multipass on|off    Transient offscreen multipass path (default: off)
  --skybox on|off       Procedural sky (default: on)
  --grid on|off         Reference grid (default: on)
  --env PRESET          dark | neutral | scientific (default: dark)
  --grid-scale X        Grid minor cell size in meters (default: 1)
  --lighting on|off     Directional lighting and shading (default: on)
  --shadow on|off       Directional shadow depth pass (default: off, 4-C1)
  --shadow-size N       Shadow map size: 1024 | 2048 | 4096 (default: 2048, 4-C1)
  --materials N         Demo material count (default demo: 4, 4-B4)
```

`--frames` and `--warmup` require `--benchmark`.

### Runtime Controls

| Input              | Action                                                       |
| ------------------ | ------------------------------------------------------------ |
| `C` / `Esc`        | Capture / release cursor (capture-mode look; Esc releases immediately) |
| `WASD`             | Move camera                                                  |
| `Space`            | Move camera up                                               |
| `Shift`            | Move camera down                                             |
| Right-click drag   | Free-fly look                                                |
| Middle-click drag  | Pan                                                          |
| Wheel              | Dolly                                                        |
| Right-click + wheel | Adjust speed multiplier (0.1x–10x)                          |
| Left click         | Select object                                                |
| `F1`               | Toggle reference grid                                        |
| `F2`               | Toggle procedural sky                                        |
| `F3`               | Cycle environment preset (dark → neutral → scientific)       |
| `Home`             | Frame the whole scene                                        |
| `R`                | Reset camera pose and speed multiplier to 1.0                |

### Example: Baseline Measurement

```bash
# Culling OFF
./sandbox --objects 100000 --culling off --present immediate --log-level info

# Culling ON (4 workers)
./sandbox --objects 100000 --culling on --workers 4 --present immediate --log-level info

# Benchmark mode: fixed frames, one report, auto exit
./sandbox --benchmark --objects 100000 --frames 1200 --warmup 120 --present immediate
```

Output includes per-frame `cpu p50/p95`, `gpu p50/p95`, `fence p50/p95`, `draws`, and segment breakdown (`record`, `cull`, `submit`).
In `--benchmark` mode the per-second summaries are replaced by one `benchmark:` report at exit.

---

## Documentation

| Document                                                          | Description                                                      |
| ----------------------------------------------------------------- | ---------------------------------------------------------------- |
| [Roadmap Index](docs/roadmap/README.md)                          | Execution tracks, maintenance gates, external library policy      |
| [Design: Sequences](docs/design/03-sequences/README.md)           | Engine initialization, frame loop, culling, job system, shutdown |
| [Roadmap Phase 1](docs/roadmap/phase1.md)                         | 100k triangles, CPU runtime, gates A/B                           |
| [Roadmap Phase 2](docs/roadmap/phase2.md)                         | glTF loading, textures, scene lifetime, gates A/B/C              |
| [Roadmap Phase 3](docs/roadmap/phase3.md)                         | 3D camera, projection, transforms, depth, culling; 3-E window UX |
| [Roadmap Phase 4](docs/roadmap/phase4.md)                         | 4-A render graph, multipass, skybox/grid, app common; 4-B materials/lighting; shadows, instancing |
| [Roadmap Phase 5](docs/roadmap/phase5.md)                         | Bindless, indirect/GPU-driven, async compute, IBL, post-processing |
| [Roadmap Phase 6](docs/roadmap/phase6.md)                         | Scientific visualization foundation: compute, volumetric, data, exploration |
| [Roadmap Phase 7](docs/roadmap/phase7.md)                         | Interaction UX, simulation core, Bullet physics                  |
| [Roadmap Phase 8](docs/roadmap/phase8.md)                         | Domain expansion: astronomy, advanced volumes, FITS/HDF5/DICOM   |
| [Benchmark: Phase 1 Baseline](docs/benchmarks/phase1-baseline.md) | 100k objects, culling on/off, immediate/FIFO                     |
| [Benchmark: Phase 3-C4](docs/benchmarks/phase3-c4.md)             | Transform, depth, and culling toggle measurements                |
| [Benchmark: Phase 4-B4](docs/benchmarks/phase4-b4.md)             | Material count 1/8 and lighting on/off cost table                 |
| [Benchmark: Concurrency](docs/benchmarks/phase1-concurrency.md)   | 100-round stress, TSan results, invariants                       |
| [Benchmark: Frame Capture](docs/benchmarks/frame-capture.md)      | Deterministic frame hashes and capture comparison baseline       |
| [Getting Started](docs/GETTING_STARTED.md)                        | Setup, build, sandbox usage, testing, contribution guidelines    |
| [Known Issues](docs/issues/0002-dzn-b8g8r8a8srgb-offscreen-device-lost.md) | dzn offscreen device-lost issue and llvmpipe workaround |
| [Coding Rules](docs/CODING_RULES.md)                              | Naming, formatting, API, concurrency conventions                 |

---

## Project Structure

```
NXT-Engine/
├── .github/
│   └── workflows/            # GitHub Actions CI (pull requests to main)
├── apps/
│   ├── common/               # nxt_app_common: logging, capture, shader loader, CLI
│   └── sandbox/              # Demo application
├── cmake/                    # CompileShaders and reusable CMake helpers
├── content/                  # App content (default demo meshes and textures)
├── docs/
│   ├── benchmarks/           # Performance baselines, concurrency results
│   ├── design/               # Architecture sequences
│   ├── roadmap/              # Phase 0-8 planning and status
│   └── issues/               # Platform-specific workarounds
├── shaders/                  # GLSL → SPIR-V (scene, sky, grid)
├── src/
│   └── nxt/
│       ├── core/             # Diagnostics, memory, jobs, time, event
│       ├── math/             # Linear algebra, geometry
│       ├── platform/         # Window/input abstraction + OS backends
│       ├── graphics/         # RHI + Vulkan backend
│       ├── renderer/         # Scene, culling, render graph, passes, camera
│       ├── engine/           # Composition, frame loop, scene, asset loading
│       └── assets/           # glTF loading, images, textures, async loading
├── tests/
│   ├── nxt/                  # Unit + stress tests (doctest), mirrors src/nxt
│   └── fixtures/             # glTF and texture test data (tests and stress runs)
├── tools/
│   ├── linux/                # tsan_test_runner.sh
│   └── win32/                # measure-baseline.ps1
├── CMakeLists.txt
├── CMakePresets.json
└── README.md
```

---

## Testing

```bash
# Default tests only (fast, no setarch)
ctest --preset gcc -L default

# Stress tests (requires setarch -R on WSL2 for TSan)
./tools/linux/tsan_test_runner.sh ctest --preset gcc-tsan -L stress

# All tests
ctest --preset gcc

# List every doctest TEST_CASE registered with CTest
ctest --preset gcc -N

# Run one test case by name
ctest --preset gcc -R '^core::event_queue::EventQueue는 capacity를 보존'

# Run every test case of one module (source file)
ctest --preset gcc -R '^core::mpsc_queue::'

# Run every test case of one suite
ctest --preset gcc -R '^core::'
```

Each doctest `TEST_CASE` is registered as its own CTest test, named
`<suite>::<module>::<test case>`, so a failure does not require running the
rest of the suite.

### Test Labels

| Label     | Targets                                                                   | Description                                       |
| --------- | ------------------------------------------------------------------------- | ------------------------------------------------- |
| `default` | default test cases of every suite                                         | Fast functional tests                             |
| `stress`  | stress test cases of `nxt_core_stress_tests`, `nxt_renderer_stress_tests` | 100-round concurrency, ThreadSanitizer compatible |

### Continuous Integration

GitHub Actions (`.github/workflows/ci.yml`) runs only on pull requests targeting `main`.
After a PR is merged, CI does not run again on the resulting `main` push.

| Job           | What it checks                                          |
| ------------- | ------------------------------------------------------- |
| `linux`       | GCC Debug build and `default` tests                     |
| `linux-asan`  | ASan/UBSan build and `default` tests                    |
| `linux-tsan`  | ThreadSanitizer build and `default` tests               |
| `windows`     | MSVC Debug build and `default` tests                    |
| `format`      | clang-format check on C++ files changed in the PR       |
| `coverage`    | Build, tests, and coverage XML report (non-blocking)    |

---

## Benchmarks

Benchmark figures depend heavily on the GPU backend, driver, and content size, so absolute times should only be compared within the same environment. All runs use the sandbox `--benchmark` mode at 1280x720.

### Hardware GPU (Windows / MSVC, RTX 4060)

AMD Ryzen 7 9800X3D, NVIDIA RTX 4060, Windows 11, MSVC RelWithDebInfo, Immediate present, 100,000 objects (clip-space regression scene).

| Config      | Draws   | CPU p50 | GPU p50 | FPS   | Throughput |
| ----------- | ------- | ------- | ------- | ----- | ---------- |
| Culling OFF | 100,000 | 4.162 ms | 1.040 ms | 231.6 | 23.2M obj/s |
| Culling ON  | 65,025  | 2.763 ms | 0.674 ms | 337.0 | 33.7M obj/s |

Culling reduces draw submissions by 35% and both CPU and GPU frame time; the workload remains CPU-bound on hashing, culling, and submission.

### Software Vulkan (Linux / WSLg, llvmpipe)

GCC RelWithDebInfo, llvmpipe (LLVM 20.1.2), 1280x720.

| Scene               | Draws | CPU p50 | GPU p50 | Peak CPU / GPU |
| ------------------- | ----- | ------- | ------- | -------------- |
| 3D fixture scene    | 2     | 0.221 ms | 1.644 ms | 208 B / 316 B |
| 100k clip-space     | 65,025 | 6.676 ms | 32.748 ms | 0 B / 4 B    |

The small 3D scene is dominated by fixed CPU submission cost on llvmpipe. The 100k-object scene exceeds the frame budget on the software rasterizer; hardware GPU numbers above are the reference for that mode.

### Loading, Scene Switching, and Reproducibility

- **Asset loading** — loading a small 3D fixture scene changes CPU p50 by at most 0.2 ms; larger content makes upload bytes scale linearly with mesh count (136 B for 1 mesh, 544 B for 4 meshes).
- **Scene switching** — a scene switch raises CPU p95 from 2.29 ms to 2.64 ms while peak CPU/GPU resource usage returns to the same baseline with no accumulation.
- **Deterministic frames** — the current default capture hash is `f98c72d6fd4fcf94`; repeated runs, culling on/off, and multipass on/off produce identical pixels, with validation errors at 0.

> Methodology and raw measurements: [100k object baseline](docs/benchmarks/phase1-baseline.md), [loading and scene-switch baseline](docs/benchmarks/phase2-baseline.md), [3D scene baseline](docs/benchmarks/phase3-baseline.md), and [frame capture](docs/benchmarks/frame-capture.md).

---

## Contributing

We welcome contributions! This is a learning-focused engine — clarity and correctness over velocity.

**See [GETTING_STARTED.md](docs/GETTING_STARTED.md) for complete setup, testing, and contribution guidelines.**

### Quick Reference

| Topic                          | Location                                                                                 |
| ------------------------------ | ---------------------------------------------------------------------------------------- |
| Prerequisites & Install        | [GETTING_STARTED.md#prerequisites](docs/GETTING_STARTED.md#prerequisites)                     |
| IDE Setup (VS Code, CLion, VS) | [GETTING_STARTED.md#ide-setup](docs/GETTING_STARTED.md#ide-setup)                             |
| Build & Test Commands          | [GETTING_STARTED.md#quick-start](docs/GETTING_STARTED.md#quick-start)                         |
| Code Style & Conventions       | [GETTING_STARTED.md#code-style](docs/GETTING_STARTED.md#code-style)                           |
| Commit / PR Guidelines         | [GETTING_STARTED.md#commit-style](docs/GETTING_STARTED.md#commit-style)                       |
| Architecture Guidelines        | [GETTING_STARTED.md#architecture-guidelines](docs/GETTING_STARTED.md#architecture-guidelines) |
| Debugging Common Issues        | [GETTING_STARTED.md#common-issues](docs/GETTING_STARTED.md#common-issues)                     |

---

## License

MIT License — see [LICENSE](LICENSE) for details.

---

## Status

**Phase 0: Complete** ✅
Triangle rendering, window, Vulkan instance/device/swapchain, frame loop.

**Phase 1: Complete** ✅
CPU runtime, parallel culling, concurrency verification all passing.

**Phase 2: Complete** ✅
glTF loading, texture and mesh registry, scene lifetime, asynchronous asset loading.

**Phase 3: In progress** 🚧
3D camera, perspective projection, world transforms, depth buffer, and frustum culling
are complete through 3-D. 3-E1 free-fly camera controls are implemented; 3-E2 regression and documentation work remains.

**Phase 4: In progress** 🚧
4-A render graph is complete: pass/resource contracts, transient pool, barrier planning,
frame integration, multipass proof, procedural sky/grid environment, and app common library.
4-B materials and lighting, 4-C shadows, and 4-D draw-call reduction are planned.

**Phase 5: Planning** 📋
Bindless, indirect/GPU-driven, async compute, IBL, post-processing.

**Phase 6: Planning** 📋
Scientific visualization foundation: compute pipeline, volumetric rendering, data pipeline, exploration.

**Phase 7: Planning** 📋
Interaction UX, deterministic simulation core, Bullet physics integration.

**Phase 8: Planning** 📋
Domain expansion: astronomy simulation, advanced volumes, FITS/HDF5/DICOM.

---

_Built for learning. Not a production engine._
