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
  - [Job System (1-B1 → 1-B7)](#job-system-1-b1--1-b7)
  - [Parallel Culling (1-B8)](#parallel-culling-1-b8)
  - [Concurrency Verification (1-B9)](#concurrency-verification-1-b9)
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
- [Performance Baseline (Phase 1)](#performance-baseline-phase-1)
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

The engine is developed in phases. **Phase 1** (current) establishes the CPU runtime and validates parallel culling at 100k objects. **Phase 2** adds glTF scene loading and resource management.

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
            Renderer["Renderer\nCull · Record"]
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

| Module         | Purpose                                | Key Types                                       |
| -------------- | -------------------------------------- | ----------------------------------------------- |
| `nxt_core`     | Diagnostics, memory, concurrency, time | `LogManager`, `Arena`, `Scheduler`, `Profiler`  |
| `nxt_math`     | Linear algebra, geometry, culling      | `Vec3`, `Mat4`, `Frustum`, `AABB`               |
| `nxt_platform` | Window abstraction (Win32/Wayland)     | `Window`, `EventLoop`                           |
| `nxt_graphics` | RHI + Vulkan backend                   | `Device`, `Swapchain`, `CommandEncoder`         |
| `nxt_renderer` | Scene rendering, culling, passes       | `Renderer`, `World`, `DrawList`, `TrianglePass` |
| `nxt_engine`   | Composition, frame orchestration       | `Engine`, `FrameLoop`, `EngineDesc`             |
| `nxt_assets`   | Resource loading (planned)             | —                                               |

---

## Features

### Job System (1-B1 → 1-B7)

- **SPSC queue** — Lock-free, cache-line padded, fixed capacity
- **Worker threads** — Dedicated queue per worker, `atomic::wait` signaling
- **Scheduler** — Round-robin submission, single `JobCounter` per batch, owner-thread enforcement
- **parallelFor** — Range splitting (`workers × 4` chunks), remainder distribution, order-preserving merge

### Parallel Culling (1-B8)

- World split into contiguous chunks (`min(objects, workers × 4)`)
- Each worker writes to cache-line-aligned `DrawListChunk` (64-byte aligned)
- Chunks merged in submission order → draw order = world order
- Slot reuse across frames — no reallocation after first frame

### Concurrency Verification (1-B9)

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
  --objects N          Object count (default: 100000)
  --culling on|off     Enable frustum culling (default: on)
  --workers N          Worker threads (0 = auto, default: 0)
  --present MODE       fifo | mailbox | immediate (default: fifo)
  --log-level LEVEL    trace | debug | info | warn | error | fatal
  --profiler on|off     Enable CPU scope profiling (default: on)
  --benchmark          Fixed frames, one report, auto exit
  --frames N           Benchmark frames to measure (default: 600)
  --warmup N           Frames to discard before measuring (default: 60)
  --multipass on|off   Transient offscreen multipass path (default: off)
  --skybox on|off      Procedural sky (default: on)
  --grid on|off        Reference grid (default: on)
  --env PRESET         dark | neutral | scientific (default: dark)
  --grid-scale X       Grid minor cell size in meters (default: 1)
```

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
| [Roadmap Phase 4](docs/roadmap/phase4.md)                         | Render graph, materials, lighting, shadows, instancing, skybox/grid |
| [Roadmap Phase 5](docs/roadmap/phase5.md)                         | Bindless, indirect/GPU-driven, async compute, IBL, post-processing |
| [Roadmap Phase 6](docs/roadmap/phase6.md)                         | Scientific visualization foundation: compute, volumetric, data, exploration |
| [Roadmap Phase 7](docs/roadmap/phase7.md)                         | Interaction UX, simulation core, Bullet physics                  |
| [Roadmap Phase 8](docs/roadmap/phase8.md)                         | Domain expansion: astronomy, advanced volumes, FITS/HDF5/DICOM   |
| [Benchmark: Phase 1 Baseline](docs/benchmarks/phase1-baseline.md) | 100k objects, culling on/off, immediate/FIFO                     |
| [Benchmark: Phase 3-C4](docs/benchmarks/phase3-c4.md)             | Transform, depth, and culling toggle measurements                |
| [Benchmark: Concurrency](docs/benchmarks/phase1-concurrency.md)   | 100-round stress, TSan results, invariants                       |
| [Coding Rules](docs/CODING_RULES.md)                              | Naming, formatting, API, concurrency conventions                 |

---

## Project Structure

```
NXT-Engine/
├── apps/
│   └── sandbox/              # Demo application
├── docs/
│   ├── benchmarks/           # Performance baselines, concurrency results
│   ├── design/               # Architecture sequences
│   ├── roadmap/              # Phase 0/1/2/3/4/5/6/7 planning
│   └── issues/               # Platform-specific workarounds
├── shaders/                  # GLSL → SPIR-V
├── src/
│   └── nxt/
│       ├── core/             # Diagnostics, memory, jobs, time, event
│       ├── math/             # Linear algebra, geometry
│       ├── platform/         # Window abstraction + OS backends
│       ├── graphics/         # RHI + Vulkan backend
│       ├── renderer/         # Scene, culling, passes, camera
│       ├── engine/           # Composition, frame loop, scene, asset loading
│       └── assets/           # Resource loading (loading, glTF, image, texture)
├── tests/
│   ├── nxt/                  # Unit + stress tests (doctest), mirrors src/nxt
│   └── fixtures/             # glTF and texture test data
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

---

## Performance Baseline (Phase 1)

| Config      | Objects | Workers | CPU p50 | GPU p50 | Draws   |
| ----------- | ------- | ------- | ------- | ------- | ------- |
| Culling OFF | 100,000 | 1       | 3.85 ms | 1.04 ms | 100,000 |
| Culling ON  | 100,000 | 1       | 2.89 ms | 0.68 ms | 65,025  |
| Culling ON  | 100,000 | 8       | ~2.3 ms | ~0.6 ms | 65,025  |

> Measured on AMD Ryzen 7 9800X3D / RTX 4060 / Windows 11 / MSVC RelWithDebInfo.
> See [phase1-baseline.md](docs/benchmarks/phase1-baseline.md) for full methodology.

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
3D camera, perspective projection, world transforms, depth buffer, frustum culling
complete (3-C). 3-D baseline and 3-E window UX are planned.

**Phase 4: Planning** 📋
Render graph, materials and lighting, shadows, instancing, skybox/grid.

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
