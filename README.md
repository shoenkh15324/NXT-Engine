<p align="center">
  <img src="docs/assets/readme/banner.svg" alt="NXT-Engine — a modern C++20 / Vulkan 1.3 rendering engine" width="100%">
</p>

<p align="center">
  <img src="docs/assets/readme/hero.webp" alt="NXT-Engine sandbox demo scene with textured materials, sky, grid, shadows, and HDR post-processing" width="100%">
</p>

<p align="center"><sub>NXT-Engine sandbox demo — bindless materials, directional shadows, GPU IBL, and HDR bloom/ACES tonemapping. Captured at 1280×720 from the real render path.</sub></p>

<p align="center">
  <a href="#overview">Overview</a> ·
  <a href="#features">Features</a> ·
  <a href="#architecture">Architecture</a> ·
  <a href="#performance">Performance</a> ·
  <a href="#build-and-run">Build &amp; Run</a> ·
  <a href="#project-structure">Project Structure</a> ·
  <a href="#roadmap">Roadmap</a> ·
  <a href="#documentation">Documentation</a>
</p>

---

## Overview

**NXT-Engine** is a from-scratch C++20 / Vulkan 1.3 rendering engine built for learning and serious systems work. It is not a thin layer over a framework: the repository owns its job scheduler, RHI abstraction, glTF/texture pipeline, render graph, renderer passes, engine loop, and benchmark harness.

The project is shaped by four principles:

- **Explicit concurrency** — an owner-thread job scheduler, per-worker SPSC queues, a job counter, and deterministic fake-thread tests for the CPU runtime.
- **Data-oriented foundations** — cache-friendly structures, persistent mapped upload slots, deterministic descriptor indices, and explicit ownership/lifetime contracts.
- **Architecture before tricks** — a declarative frame graph, a backend-independent RHI boundary, and opt-in GPU-driven paths with well-defined fallbacks.
- **Measured changes** — every major rendering path is compared in reproducible benchmarks with CPU/GPU timings, resource snapshots, and frame-capture verification.

Phases 0–5 are complete. The engine currently ships a runnable sandbox demo, a bindless material path, directional shadows, procedural/cubemap sky, GPU-generated IBL, HDR bloom/ACES post-processing, instanced rendering, and opt-in CPU indirect / GPU-culling / multi-indirect paths. The working tree validates with **620 default tests** and **61 stress tests**.

> NXT-Engine is an educational, systems-first engine—not a production game engine. Implemented features and planned work are kept separate below.

---

## Features

### Rendering pipeline and frame graph

- **Declarative `RenderGraph`** — passes declare reads, writes, usages, and callbacks; `compile()` validates cycles, missing producers, and duplicate writes, then produces deterministic order, barriers, and transient lifetimes.
- **Frame-local `TransientPool`** — reuses HDR scene, bloom, offscreen color, and depth-like temporary images by format/extent/mip/usage, with no per-frame image creation after warmup.
- **Pass set** — `ComputePass`, GPU IBL generation, `ShadowPass`, `EnvironmentPass` (sky + grid), `ScenePass`, `PostProcessPass`, and `CopyPass`.
- **Fallback discipline** — a graph compile failure falls back to direct `ScenePass` recording; device/feature limitations select CPU or per-object paths instead of failing silently.

### GPU-driven rendering

- **Bindless materials** — `BindlessHeap` provides deterministic LIFO descriptor allocation, while `BindlessMaterialSet` holds fixed 64-entry texture/material arrays and per-frame-lane material UBOs. A per-texture descriptor-set path remains available for comparison.
- **Indirect rendering** — CPU-built `DrawIndirect`/`DrawIndexedIndirect` arguments with 16 frame slots and separate non-indexed/indexed buffers.
- **GPU culling** — `indirect_cull.comp` performs frustum culling and order-preserving compaction on the GPU with 64-lane workgroups and multi-stage scan/compaction.
- **Multi-indirect rendering** — stable segment grouping, `IndirectObjectRecord` storage, `drawIndirectCount`/`drawIndexedIndirectCount`, and 32,768-source compute chunks.
- **Opt-in by design** — `--indirect`, `--gpu-cull`, `--multi-indirect`, `--async-compute`, `--transfer-queue`, and `--indirect-verify` are explicit switches; unsupported devices fall back to CPU/graphics-queue paths. GPU-driven paths are **not** the default.

### Lighting, shadows, environment, and post-processing

- **Materials and lighting** — base-color factor/texture, metallic, and roughness with a directional light, Lambert diffuse, GGX specular, and constant ambient.
- **Directional shadow map** — 1024/2048/4096 depth-only maps, slope-scaled bias, normal offset, caster filtering, and 3×3 PCF comparison sampling.
- **Sky and grid** — procedural sky or pre-filtered environment cubemap, plus a shader-drawn grid with presets and runtime controls.
- **GPU IBL** — persistent irradiance cubemap, pre-filtered cubemap mip chain, and BRDF LUT generated once on the GPU in the first frame graph; camera-dependent reflections update every frame.
- **HDR post-processing** — half-resolution bloom extraction, separable Gaussian blur, ACES tonemap, exposure control, and linear→sRGB output through the swapchain attachment.
- **Not implemented** — point/spot lights, CSM, dynamic environment capture, normal maps, transparency/OIT, FXAA/TAA, and volumetric rendering remain future work.

<p align="center">
  <img src="docs/assets/readme/shadow-fixture.webp" alt="NXT-Engine shadow fixture scene showing directional shadow map bias and 3x3 PCF" width="100%">
</p>

<p align="center"><sub>Shadow fixture — procedural boxes and plane rendered with the directional shadow pass, bias, normal offset, and 3×3 PCF.</sub></p>

### Instancing and batching

- **`BatchList`** groups visible objects by mesh, material, pipeline state, and space while preserving world order.
- **`InstanceUploader`** keeps 16 persistent mapped frame-lane buffers and uploads 80-byte `InstanceData` records without per-frame allocation.
- **One batch, one draw** — per-instance vertex attributes on binding 1 drive the instanced pipeline; failed uploads fall back to per-object drawing.

<p align="center">
  <img src="docs/assets/readme/instancing.webp" alt="NXT-Engine instanced scene with 512 colored cubes rendered in a grid" width="100%">
</p>

<p align="center"><sub>Instanced scene — 512 objects rendered through the batch-based instancing path.</sub></p>

### Runtime, assets, and diagnostics

- **Asset pipeline** — glTF container/validate/resolve/URI stages, contract-checked CPU meshes and images, async loading with a dedicated worker scheduler, frame-budgeted GPU uploads, and deferred destruction.
- **Queue model** — RHI roles for graphics, compute, and transfer; dedicated queue families are used when available and fall back to the graphics queue otherwise.
- **CPU job system** — `Scheduler` → `WorkerPool` → `Worker` → `JobCounter`, with `ThreadSource` abstraction, deterministic fake-thread tests, and TSan-friendly stress coverage.
- **Measurement** — `FrameStats` reports p50/p95 CPU/GPU times, segment timing (`record`, `cull`, `batch`, `graph`, `submit`), GPU timestamps, resource snapshots, JSON benchmark reports, and deterministic PPM frame captures.
- **Sanitizer presets** — `gcc-asan` (ASan/UBSan) and `gcc-tsan` (ThreadSanitizer) are part of the CMake preset matrix.

---

## Architecture

<p align="center">
  <img src="docs/assets/readme/architecture.svg" alt="NXT-Engine architecture diagram showing layered modules and renderer subsystems" width="100%">
</p>

| Module | Responsibility | Representative types |
|---|---|---|
| `nxt_core` | Diagnostics, memory, concurrency, events, jobs, time | `Scheduler`, `JobCounter`, `Profiler`, `EventQueue` |
| `nxt_math` | Linear algebra, transforms, bounds, frustums | `Vec3`, `Vec4`, `Mat4`, `Aabb`, `Frustum` |
| `nxt_platform` | Window/input/filesystem abstraction with Wayland and Win32 backends | `Window`, `InputState`, `filesystem` |
| `nxt_graphics` | Backend-independent RHI plus Vulkan 1.3 implementation | `Device`, `Swapchain`, `CommandEncoder`, `DescriptorSet` |
| `nxt_renderer` | Scene data, frame graph, passes, resources, GPU-driven paths | `Renderer`, `RenderGraph`, `TransientPool`, `ScenePass`, `IndirectGpuWriter` |
| `nxt_engine` | Subsystem composition, frame loop, scene bridge, feature flags | `Engine`, `FrameLoop`, `AssetLoader`, `RenderFeatures` |
| `nxt_assets` | glTF loading, image decoding, CPU contracts, async asset manager | `AssetManager`, `AsyncAssetLoader`, `CpuMesh`, `CpuImage` |
| `nxt_app_common` | Shared application utilities | CLI parser, logging, shader loader, capture |

**Dependency rule:** higher layers depend on lower layers, and backend details stay behind the RHI. Renderer, engine, and sandbox code does not include Vulkan types directly.

### Frame graph

<p align="center">
  <img src="docs/assets/readme/frame-graph.svg" alt="NXT-Engine frame graph pass order and compile/execute pipeline" width="100%">
</p>

The default sandbox pass order is:

```text
compute → iblIrradiance → iblPrefilter → iblBrdf → shadow → sky → scene → grid
        → bloomExtract → bloomBlurH → bloomBlurV → tonemap
```

- IBL generation runs only on the first frame; later frames sample the persistent cubemaps.
- `--postprocess off` replaces the bloom/tonemap chain with the LDR offscreen + `CopyPass` path (or direct swapchain rendering).
- `shadow`, `sky`, and `grid` are conditionally declared from `FrameContext`/environment settings.
- GPU culling and multi-indirect compute work uses a separate compute encoder and writes frame-slot indirect buffers before `ScenePass` consumes them.

---

## Performance

All figures below are from the repository's benchmark reports. Absolute timings are environment-specific; do not compare numbers across different GPUs, drivers, builds, or scene configurations.

**Benchmark environment**

| Item | Value |
|---|---|
| Host / GPU | WSL2 + WSLg, Microsoft Direct3D12 (NVIDIA GeForce RTX 4060), dzn Vulkan 1.2.363 |
| Build | GCC C++20, RelWithDebInfo (`build/gcc-bench`, tests off) |
| Resolution | 1280×720 |
| Present | `--present immediate` requested; dzn falls back to FIFO |
| Warmup / frames | 30 / 60 (performance tables) |

### Default demo (Phase 5-D6, same build and environment)

| Metric | Value |
|---|---:|
| CPU p50 / p95 | 1.962 / 2.329 ms |
| GPU p50 / p95 | 0.451 / 0.461 ms |
| Scene draws / graph passes | 9 / 9 |
| Pipeline creations | 0 |
| IBL / post-process memory | 6.09 MiB / 24.61 MiB |
| 300-frame lifetime stress | `baselineRestored=true` |

IBL generation is a one-time first-frame cost (about 0.45 ms / 6.09 MiB default); later frames only sample it. HDR post-processing adds about 0.135 ms of GPU time per frame and 24.61 MiB of transient memory. Both remain enabled by default in the demo (Phase 5-D5).

### GPU-driven 100k object sweep (Phase 5-C6)

Conditions: `--scene objects --objects 100000 --bindless off --instancing off --multidraw off --shadow off`, 30 warmup / 60 measured frames, same WSLg/dzn environment.

| Path | Draws | CPU record p50 | CPU frame p50 | GPU frame p50 | Compute p50 |
|---|---:|---:|---:|---:|---:|
| Per-object (`--indirect off`) | 65,025 | 23.854 ms | 25.017 ms | 0.891 ms | 0.004 ms |
| CPU-cull multi-indirect (`--indirect on --multi-indirect on --async-compute on`) | 2 | 9.178 ms | 11.033 ms | 1.440 ms | 1.996 ms |
| GPU-cull + multi-indirect (`--indirect on --gpu-cull on --multi-indirect on --async-compute on`) | 4 | 12.684 ms | 14.891 ms | 1.505 ms | 2.531 ms |

The GPU-driven paths reduce CPU record cost substantially at 100k objects, but the multi-indirect / GPU-cull slot buffers require about **182 MiB** for this configuration and add low-load overhead. They therefore remain opt-in with a default of `off`.

**Reproduction:**

```bash
cmake --preset gcc-bench
cmake --build --preset gcc-bench

./build/gcc-bench/apps/sandbox/sandbox --benchmark --scene demo \
  --present immediate --warmup 30 --frames 60 --report-json demo.json

./build/gcc-bench/apps/sandbox/sandbox --benchmark --scene objects --objects 100000 \
  --shadow off --bindless off --instancing off --multidraw off \
  --indirect on --gpu-cull on --multi-indirect on --async-compute on \
  --present immediate --warmup 30 --frames 60 --report-json objects.json
```

Methodology and full result tables: [Phase 5-C6](docs/benchmarks/phase5/phase5-c6.md), [Phase 5-D5](docs/benchmarks/phase5/phase5-d5.md), [Phase 5-D6](docs/benchmarks/phase5/phase5-d6.md), and [Phase 4 baseline](docs/benchmarks/phase4/phase4-baseline.md).

---

## Build and Run

### Requirements

- CMake **3.25+**, Ninja **1.11+**, Python **3.8+**
- C++20 compiler: GCC **13+**, Clang **16+**, or MSVC **19.40+**
- Vulkan SDK **1.3+** (Vulkan loader, validation layers optional, `glslangValidator`)
- Linux/WSL2: Wayland client/protocols, `libxkbcommon`, `libdecor`
- Windows: Vulkan SDK and MSVC toolchain

### Linux / WSL2 (GCC)

```bash
cmake --preset gcc
cmake --build --preset gcc-debug

# Fast functional tests
ctest --preset gcc -L default

# Full test set, including stress-labeled tests
ctest --preset gcc

# Run the default 3D demo
./build/gcc/apps/sandbox/sandbox --log-level info
```

### Windows (MSVC)

```powershell
cmake --preset msvc
cmake --build --preset msvc-debug
ctest --preset msvc -L default

# Benchmark build
cmake --preset msvc-bench
cmake --build --preset msvc-bench
```

### Sandbox examples

```bash
# Default demo: 8 content objects + floor, shadows, IBL, HDR post FX, instancing
./build/gcc/apps/sandbox/sandbox --log-level info

# Shadow fixture
./build/gcc/apps/sandbox/sandbox --scene shadow-fixture --log-level info

# 100,000-object clip-space culling benchmark
./build/gcc/apps/sandbox/sandbox --benchmark --scene objects --objects 100000 \
  --culling on --workers 4 --present immediate --warmup 30 --frames 60

# Deterministic frame capture
./build/gcc/apps/sandbox/sandbox --benchmark --present immediate \
  --scene demo --warmup 15 --frames 15 --capture-frame 25 \
  --capture capture.ppm --capture-json capture.json
```

`--report-json` works with `--benchmark`; `--capture` writes a PPM frame and can be compared with `tools/compare_frames.py`. The full sandbox option list, runtime controls, and test details live in [docs/GETTING_STARTED.md](docs/GETTING_STARTED.md).

### Sanitizers and testing

```bash
# ASan + UBSan
cmake --preset gcc-asan
cmake --build --preset gcc-asan
ctest --preset gcc-asan -L default

# ThreadSanitizer
cmake --preset gcc-tsan
cmake --build --preset gcc-tsan
./tools/linux/tsan_test_runner.sh ctest --preset gcc-tsan -L stress
```

Each doctest `TEST_CASE` is registered as an individual CTest case named `<suite>::<module>::<test case>`. The suite currently has **620 default tests** and **61 stress tests** covering jobs, events, renderer contracts, queues, graph/transient pools, upload/indirect contracts, engine scene lifetimes, and sanitizer gates.

GitHub Actions runs Linux GCC and Windows MSVC default tests plus changed-line format checks on pull requests; ASan/UBSan, TSan, and coverage jobs run on schedule or manual dispatch (`.github/workflows/ci.yml`).

---

## Project Structure

```text
NXT-Engine/
├── apps/
│   ├── common/              # CLI, logging, shader loader, capture helpers
│   └── sandbox/             # demo, benchmark, stress, and capture application
├── content/                 # demo meshes and textures
├── docs/
│   ├── assets/readme/       # README captures and SVG diagrams
│   ├── benchmarks/          # measured baseline and Phase 5 reports
│   ├── design/              # architecture, component, sequence, and data-flow docs
│   ├── issues/              # platform/driver workarounds
│   └── roadmap/             # phase plans and gates
├── shaders/                 # GLSL → SPIR-V (scene, env, shadow, compute, ibl, postprocess)
├── src/nxt/
│   ├── core/                # diagnostics, memory, events, jobs, concurrency, time
│   ├── math/                # vectors, matrices, transforms, bounds, frustum
│   ├── platform/            # window/input/filesystem + Wayland/Win32 backends
│   ├── graphics/            # RHI (rhi/) + Vulkan 1.3 backend (backends/vulkan/)
│   ├── renderer/            # frame graph, passes, indirect/GPU-driven, IBL, post FX
│   ├── engine/              # engine, frame loop, features, benchmark, scene
│   └── assets/              # glTF, image decode, texture/material contracts, async loading
├── tests/
│   ├── nxt/                 # unit + stress tests mirroring src/nxt
│   └── fixtures/            # glTF and texture fixtures
├── tools/                   # frame comparison, fixtures, TSan runner, benchmark scripts
├── CMakeLists.txt
├── CMakePresets.json
└── README.md
```

---

## Roadmap

| Phase | Status | Focus |
|---|---|---|
| 0 | **Complete** | Vulkan foundation, platform abstraction, RHI, frame loop |
| 1 | **Complete** | CPU job system, SPSC/MPSC queues, parallel culling, concurrency verification |
| 2 | **Complete** | glTF/assets, textures, async loading, scene lifetime |
| 3 | Core complete; UX follow-up open | 3D camera, projection, transforms, depth, culling, Free Fly input |
| 4 | **Complete** | Render graph, multipass, environment, materials/lighting, shadows, instancing |
| 5 | **Complete** | Bindless, indirect/GPU-driven paths, queue roles, GPU IBL, HDR post-processing, sanitizer/lifetime gate |
| 6 | **Next / planned** | Scientific visualization foundation: compute dataflow, volumetric rendering, scientific data |
| 7 | Planned | Interaction UX, deterministic simulation core, Bullet physics integration |
| 8 | Planned | Astronomy, advanced volumes, FITS/HDF5/DICOM domain expansion |

**Current limits:** FXAA/TAA, point/spot lights, CSM, dynamic environment capture, normal maps, transparency/OIT, and device-lost/OOM recovery are not implemented. Shadow rendering still records per-object draws. GPU-driven and async paths are opt-in; the engine follows a fail-fast policy for unrecoverable GPU errors.

Detailed gates and deliverables: [docs/roadmap/README.md](docs/roadmap/README.md) and [docs/benchmarks/phase5/phase5-d6.md](docs/benchmarks/phase5/phase5-d6.md).

---

## Documentation

| Document | What it covers |
|---|---|
| [Code Map](docs/design/01-code-map.md) | Fast source, test, and verification lookup by module |
| [Architecture Overview](docs/design/01-overview/architecture.md) | Layers, threading, frame flow, rendering architecture |
| [Renderer Design](docs/design/02-components/renderer.md) | Renderer, frame graph, passes, GPU-driven paths, post FX |
| [ScenePass Deep Dive](docs/design/03-pipeline/passes/scene-pass.md) | Descriptor sets, draw-path priority, shader contracts, IBL |
| [Getting Started](docs/GETTING_STARTED.md) | Full setup, sandbox options, tests, presets, troubleshooting |
| [Phase 5-C6](docs/benchmarks/phase5/phase5-c6.md) | GPU culling, multi-indirect, async compute measurements |
| [Phase 5-D6](docs/benchmarks/phase5/phase5-d6.md) | Phase 5 maintenance gate, sanitizers, lifetime stress, debt register |
| [README Assets](docs/assets/readme/README.md) | Capture commands and provenance for the visual assets in this README |
| [Coding Rules](docs/CODING_RULES.md) | Naming, ownership, API, concurrency, and diagnostics conventions |

---

## Contributing

Contributions are welcome. This is a learning-focused engine: clarity, correctness, measurable behavior, and clear ownership matter more than velocity. New rendering paths should include tests or benchmarks, document their fallback behavior, and update the relevant design and benchmark docs.

See [docs/GETTING_STARTED.md](docs/GETTING_STARTED.md) for setup and contribution guidance and [docs/CODING_RULES.md](docs/CODING_RULES.md) for conventions.

---

## License

MIT License — see [LICENSE](LICENSE) for details.
