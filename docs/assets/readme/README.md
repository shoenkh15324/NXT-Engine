# README visual assets

This directory contains the self-hosted visual assets used by the top-level
[README](../../../README.md). The raster images are real captures from the
NXT-Engine sandbox, converted to WebP for GitHub-friendly file sizes; the SVG
files are hand-authored diagrams and branding for the project.

## Captures

All captures were produced from `build/gcc/apps/sandbox/sandbox` on
2026-12-30 (WSL2 / WSLg / dzn, 1280×720) using the `--benchmark` auto-exit path.

| Asset | Source command |
|---|---|
| `hero.webp` | `sandbox --benchmark --present immediate --scene demo --skybox procedural --exposure 0.48 --camera-eye 2.6 1.5 3.6 --camera-target 0 0.65 0 --warmup 15 --frames 15 --capture-frame 25 --capture hero.ppm` |
| `shadow-fixture.webp` | `sandbox --benchmark --present immediate --scene shadow-fixture --skybox procedural --exposure 0.7 --camera-eye 3.4 2.4 4.8 --camera-target 0 0.8 0 --warmup 15 --frames 15 --capture-frame 25 --capture shadow-fixture.ppm` |
| `instancing.webp` | `sandbox --benchmark --present immediate --scene instances --instances 512 --shadow off --skybox procedural --exposure 0.65 --camera-eye 0 2 5 --camera-target 0 2.1 0 --warmup 15 --frames 15 --capture-frame 25 --capture instancing.ppm` |

The command name in the table is shorthand for the full path
`build/gcc/apps/sandbox/sandbox`; no image editing or pixel modification was applied
to the captures beyond converting PPM to WebP.

## Diagrams and branding

- `banner.svg` — project banner and stack summary.
- `architecture.svg` — module layers, dependency direction, and renderer subsystems.
- `frame-graph.svg` — frame graph pass order and compile/execute pipeline.

The SVGs are self-contained, use no external fonts or network resources, and
are designed to remain readable on both GitHub dark and light themes.
