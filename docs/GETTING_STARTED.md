# Getting Started with NXT Engine

Complete setup guide for building, running, and developing with NXT Engine.

---

## Prerequisites

### Required Tools

| Tool           | Minimum Version                | Windows                                         | Linux (Ubuntu/Debian)              | macOS                     |
| -------------- | ------------------------------ | ----------------------------------------------- | ---------------------------------- | ------------------------- |
| **CMake**      | 3.25                           | `winget install Kitware.CMake`                  | `sudo apt install cmake`           | `brew install cmake`      |
| **Compiler**   | GCC 13 / Clang 16 / MSVC 19.40 | VS 2022 17.8+                                   | `sudo apt install g++-13 clang-16` | Xcode 15+                 |
| **Vulkan SDK** | 1.3                            | [Lunarg Installer](https://vulkan.lunarg.com/)  | `sudo apt install vulkan-sdk`      | `brew install vulkan-sdk` |
| **Ninja**      | 1.11                           | `winget install Ninja-build.Ninja`              | `sudo apt install ninja-build`     | `brew install ninja`      |
| **Python**     | 3.8                            | Included in VS / `winget install Python.Python` | `sudo apt install python3`         | `brew install python`     |
| **Git**        | 2.30                           | `winget install Git.Git`                        | `sudo apt install git`             | `brew install git`        |

### GPU & Driver Requirements

| Platform    | Requirement                                                |
| ----------- | ---------------------------------------------------------- |
| **Windows** | NVIDIA 550+ / AMD 24.3+ / Intel 31.0+ (Vulkan 1.3 support) |
| **Linux**   | Mesa 23.3+ (AMD/Intel), NVIDIA 550+ proprietary            |
| **WSL2**    | Windows 11 22H2+, WSLg, GPU driver in Windows host         |

### Verify Installation

```bash
# All platforms
cmake --version          # 3.25+
ninja --version          # 1.11+
python3 --version        # 3.8+
vulkaninfo --summary     # Shows GPU + Vulkan 1.3

# Linux only
g++ --version            # 13+
clang --version          # 16+

# Windows (PowerShell)
cl                       # MSVC version
```

---

## Quick Start

### 1. Clone Repository

```bash
git clone https://github.com/your-org/NXT-Engine.git
cd NXT-Engine

# Configure line endings (important for cross-platform)
git config core.autocrlf input
```

### 2. Configure & Build

#### Linux / WSL2 (GCC)

```bash
# Debug + Tests (development)
cmake --preset gcc
cmake --build --preset gcc-debug

# Release + Tests (performance)
cmake --preset gcc-release
cmake --build --preset gcc-release
```

#### Windows (MSVC)

```powershell
# Debug + Tests
cmake --preset msvc
cmake --build --preset msvc-debug

# Release + Tests
cmake --preset msvc
cmake --build --preset msvc-release
```

### 3. Run Tests

```bash
# Fast: functional tests only (~2 sec)
ctest --preset gcc -L default

# Full: includes 100-round stress tests (~2 min)
ctest --preset gcc

# ThreadSanitizer (Linux/WSL2 only)
./tools/linux/tsan_test_runner.sh ctest --preset gcc-tsan -L stress

# List individual test cases
ctest --preset gcc -N

# Run one test case by name
ctest --preset gcc -R '^core::event_queue::EventQueue는 capacity를 보존'

# Run every test case of one module (source file)
ctest --preset gcc -R '^core::mpsc_queue::'

# Run every test case of one suite
ctest --preset gcc -R '^core::'
```

Each doctest `TEST_CASE` is registered as a separate CTest test. Names have the
form `<suite>::<module>::<test case>`, so the suite and source-file groups can
be selected with a regex.

### 4. Run Sandbox

```bash
# Basic run (100k objects, culling on, auto workers)
./build/gcc/apps/sandbox/sandbox --log-level info

# Baseline measurement (culling OFF)
./build/gcc/apps/sandbox/sandbox --objects 100000 --culling off --present immediate --log-level info

# Baseline measurement (culling ON, 4 workers)
./build/gcc/apps/sandbox/sandbox --objects 100000 --culling on --workers 4 --present immediate --log-level info
```

---

## Build Presets Reference

| Preset         | Generator | Config         | Tests | Sanitizer | Use Case            |
| -------------- | --------- | -------------- | ----- | --------- | ------------------- |
| `gcc`          | Ninja     | Debug          | ✅    | ❌        | Daily development   |
| `gcc-release`  | Ninja     | RelWithDebInfo | ✅    | ❌        | Performance testing |
| `gcc-tsan`     | Ninja     | Debug          | ✅    | ✅        | Data race detection |
| `gcc-bench`    | Ninja     | RelWithDebInfo | ❌    | ❌        | Benchmarks          |
| `msvc`         | Ninja     | Debug          | ✅    | ❌        | Windows dev         |
| `msvc-release` | Ninja     | Release        | ✅    | ❌        | Windows perf        |
| `msvc-bench`   | Ninja     | RelWithDebInfo | ❌    | ❌        | Windows bench       |
| `mingw`        | Ninja     | Debug          | ✅    | ❌        | MinGW cross-compile |

### Manual Configuration (Advanced)

```bash
# Custom build directory
cmake -B build/custom \
  -DCMAKE_BUILD_TYPE=Debug \
  -DNXT_BUILD_TESTS=ON \
  -DCMAKE_CXX_COMPILER=g++-13 \
  -GNinja

cmake --build build/custom
```

---

## Sandbox Options

```bash
./sandbox [options]

Options:
  --objects N           Object count (default: 100000, min: 1)
  --culling on|off      Frustum culling (default: on)
  --workers N           Worker threads, 0 = auto (default: 0)
  --present MODE        fifo | mailbox | immediate (default: fifo)
  --log-level LEVEL     trace | debug | info | warn | error | fatal
  --profiler on|off     Enable CPU scope profiling (default: on)
  --benchmark           Run fixed frames, print one report, exit
  --frames N            Benchmark frames to measure (default: 600)
  --warmup N            Frames to discard before measuring (default: 60)
```

`--frames` · `--warmup`는 `--benchmark`와 함께 쓸 때만 유효하다.

### Preset Examples

```bash
# Minimum: verify it runs
./sandbox --objects 1000 --log-level warn

# Development: see frame breakdown
./sandbox --objects 50000 --culling on --workers 4 --log-level info

# Benchmark: consistent measurement
./sandbox --objects 100000 --culling on --workers 4 --present immediate --log-level info

# Benchmark mode: fixed frames, one report, auto exit
./sandbox --benchmark --objects 100000 --frames 1200 --warmup 120 --present immediate
```

### Understanding Output

```
frame: n=60 cpu p50=2.89 p95=3.12ms gpu p50=0.68 p95=0.74ms fence p50=0.01 p95=0.02ms draws=65025
cpu : record p50=2.10 p95=2.45ms cull p50=0.39 p95=0.51ms submit p50=0.04 p95=0.05ms
```

| Field           | Meaning                                   |
| --------------- | ----------------------------------------- |
| `n`             | Frames in this summary window             |
| `cpu p50/p95`   | CPU frame time (median / 95th percentile) |
| `gpu p50/p95`   | GPU frame time (from timestamp queries)   |
| `fence p50/p95` | CPU wait for GPU (should be ~0)           |
| `draws`         | Draw calls submitted                      |
| `record`        | Command recording total                   |
| `cull`          | Parallel culling time (subset of record)  |
| `submit`        | Vulkan submit + present                   |

### Benchmark Report

`--benchmark`는 중간 요약 대신 마지막에 `benchmark:` 리포트를 한 번 남기고 스스로 종료한다.

```
[INFO][Engine] benchmark: settings objects=100000 frames=1200 warmup=120 workers=16 culling=on profiler=on present=immediate build=RelWithDebInfo
[INFO][Engine][FrameLoop] benchmark: result status=ok frames=1200 warmup=120 wall=3.650s fps=328.8 fps*=345.0 throughput=32.88M/s draws=65025 profiler=on
[INFO][Engine][FrameLoop] benchmark: cpu p50=2.899 p95=3.721ms gpu p50=0.678 p95=0.683ms fence p50=0.001 p95=0.002ms
[INFO][Engine][FrameLoop] benchmark: segments record p50=2.861 p95=3.675ms cull p50=0.407 p95=0.436ms submit p50=0.017 p95=0.033ms
```

`wall`은 워밍업을 뺀 측정 구간이고, `fps`는 그 구간의 실제 제시 프레임률이다.
`fps*`는 `1000 / cpu p50` 상한이다. 설정 비교는
`tools/win32/measure-benchmark.ps1`이 로그를 파싱해 표로 만든다.

---

## Running with ThreadSanitizer (Linux/WSL2)

TSan detects data races. On WSL2, ASLR must be disabled.

### Using Wrapper Script (Recommended)

```bash
# Configure TSan build
cmake --preset gcc-tsan
cmake --build --preset gcc-tsan

# Run stress tests with ASLR disabled
./tools/linux/tsan_test_runner.sh ctest --preset gcc-tsan -L stress
```

### Manual Execution

```bash
# Set ASLR off for this session
setarch "$(uname -m)" -R bash

# Then run tests
ctest --preset gcc-tsan -L stress
```

### Expected Results

- **All tests pass** — No data races in `nxt::` code
- **0 TSan reports** — every `default` test case
- **Timeouts** — `core_stress/*` 180s, `renderer_stress/*` 120s

---

## IDE Setup

### VS Code (Recommended)

**Extensions:**

- `ms-vscode.cpptools` (C/C++ IntelliSense)
- `ms-vscode.cmake-tools` (CMake integration)
- `llvm-vs-code-extensions.vscode-clangd` (Clangd LSP)
- `bierner.markdown-mermaid` (Mermaid diagrams in README)

**Settings (`.vscode/settings.json`):**

`.vscode/` is machine-local (ignored by git), so each machine needs the two
`cmake.ctest.*` lines. Without `testSuiteDelimiter`, CMake Tools shows every
CTest entry as a flat list — on every OS.

```json
{
  "cmake.useCMakePresets": "always",
  "cmake.ctest.testSuiteDelimiter": "::",
  "cmake.ctest.testSuiteDelimiterMaxOccurrence": 0,
  "clangd.arguments": ["--compile-commands-dir=${workspaceFolder}/build/msvc"]
}
```

Use `build/gcc` instead of `build/msvc` for the GCC preset (Linux/WSL). The
delimiter is a regular expression; `::` needs no escaping, but `.` would need
`\\.`.

`cmake.ctest.testSuiteDelimiter` makes the VS Code Testing view group CTest names
by `::`, so a name like `core::mpsc_queue::MpscQueue는 ...` appears as
`core` → `mpsc_queue` → test case in the tree.

Test names are generated by `tests/nxt/cmake/DiscoverTestsBySource.cmake`. On
Windows the discovery step must read the test executable's UTF-8 output through
a file (`OUTPUT_FILE` + `file(READ ... ENCODING UTF-8)`); reading it through
`OUTPUT_VARIABLE` decodes the bytes as the system code page (CP949) and corrupts
Korean test names.

**Tasks (`.vscode/tasks.json`):**

```json
{
  "version": "2.0.0",
  "tasks": [
    {
      "label": "Build Debug",
      "type": "shell",
      "command": "cmake --build --preset gcc-debug",
      "group": { "kind": "build", "isDefault": true },
      "problemMatcher": ["$gcc"]
    },
    {
      "label": "Test Default",
      "type": "shell",
      "command": "ctest --preset gcc -L default --output-on-failure",
      "group": "test"
    }
  ]
}
```

### CLion

1. **File → Open** → Select `CMakeLists.txt`
2. **Toolchains**: GCC 13 / Clang 16 / MSVC
3. **CMake Profiles**: Add `gcc`, `gcc-release`, `gcc-tsan` from `CMakePresets.json`
4. **Run Configurations**: `ctest` with `--preset gcc -L default`

### Visual Studio 2022

1. **Open → CMake** → Select folder
2. **CMake Settings**: Auto-detects `CMakePresets.json`
3. **Select Target**: `sandbox` or `nxt_core_tests`
4. **Debug → Start** (F5)

---

## Project Structure

```
NXT-Engine/
├── apps/sandbox/           # Demo application
├── docs/
│   ├── benchmarks/         # Performance data
│   ├── design/             # Architecture sequences
│   ├── roadmap/            # Phase planning
│   └── issues/             # Platform workarounds
├── shaders/                # GLSL source
├── src/nxt/
│   ├── core/               # Diagnostics, memory, jobs, time
│   ├── math/               # Linear algebra, geometry
│   ├── platform/           # Window abstraction
│   ├── graphics/           # RHI + Vulkan backend
│   ├── renderer/           # Scene, culling, passes
│   ├── engine/             # Composition, frame loop
│   └── assets/             # Resource loading (planned)
├── tests/nxt/              # Unit + stress tests
├── tools/
│   ├── linux/              # tsan_test_runner.sh
│   └── win32/              # measure-baseline.ps1, measure-benchmark.ps1
├── CMakeLists.txt
├── CMakePresets.json
├── GETTING_STARTED.md
└── README.md
```

---

## Common Issues

### TSan: "unexpected memory mapping"

**Cause:** WSL2 ASLR conflicts with TSan's reserved memory region.

**Fix:** Use `./tools/linux/tsan_test_runner.sh` or `setarch "$(uname -m)" -R`.

---

### Vulkan: "No suitable GPU found"

**Cause:** No Vulkan 1.3 compatible GPU/driver.

**Fix:**

- Windows: Update GPU driver
- Linux: `sudo apt install mesa-vulkan-drivers` (AMD/Intel) or NVIDIA proprietary
- WSL2: Ensure Windows host has Vulkan driver, WSLg enabled

---

### Build: "CMAKE_CXX_COMPILER not found"

**Cause:** Compiler not in PATH or wrong preset.

**Fix:**

```bash
# Linux: install g++-13
sudo apt install g++-13

# Use explicit compiler
cmake -B build -DCMAKE_CXX_COMPILER=g++-13 -GNinja
```

---

### Test Hang / Timeout

**Cause:** Job submitted after `scheduler.stop()`, or `JobCounter` destroyed early.

**Debug:**

```bash
# Run single test with verbose output
ctest --preset gcc -R '^core::scheduler::Scheduler' -V

# Or run the binary directly
./build/gcc/tests/nxt/core/nxt_core_tests --test-case="Scheduler*" --log-level trace

# Check for missing waitIdle()
grep -rn "scheduler.stop()" src/
```

---

### Link Error: "undefined reference to doctest::..."

**Cause:** Test target missing `main.cpp` (which has `DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN`).

**Fix:** Ensure test CMakeLists includes `main.cpp`:

```cmake
add_executable(nxt_core_stress_tests
    main.cpp          # ← required
    job_stress_test.cpp
)
```

---

## Next Steps

1. **Explore Architecture** → [docs/design/sequences.md](docs/design/sequences.md)
2. **Read Roadmap** → [docs/roadmap/phase1.md](docs/roadmap/phase1.md)
3. **Run Baseline** → [docs/benchmarks/phase1-baseline.md](docs/benchmarks/phase1-baseline.md)
4. **Contribute** → See [CONTRIBUTING](README.md#contributing) in README

---

## Support

- **Issues**: GitHub Issues for bugs/features
- **Discussions**: GitHub Discussions for questions
- **Documentation**: `/docs` folder for design docs

---

_Last updated: 2026-11-29_
