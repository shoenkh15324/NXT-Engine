#!/usr/bin/env bash
# Build and run focused tests for one NXT Engine module.
# Requires a build configured with: cmake --preset gcc

set -euo pipefail

usage() {
    cat <<'EOF'
Usage: tools/linux/verify-module.sh <module>

Modules:
  core, core-stress
  math
  platform
  graphics
  renderer, renderer-stress
  engine, engine-stress
  assets
  sandbox
EOF
}

if [[ $# -ne 1 ]]; then
    usage >&2
    exit 2
fi

module="$1"

case "$module" in
    core)            target="nxt_core_tests";            prefix="core" ;;
    core-stress)     target="nxt_core_stress_tests";     prefix="core_stress" ;;
    math)            target="nxt_math_tests";            prefix="math" ;;
    platform)        target="nxt_platform_tests";        prefix="platform" ;;
    graphics)        target="nxt_graphics_tests";        prefix="graphics" ;;
    renderer)        target="nxt_renderer_tests";        prefix="renderer" ;;
    renderer-stress) target="nxt_renderer_stress_tests"; prefix="renderer_stress" ;;
    engine)          target="nxt_engine_tests";          prefix="engine" ;;
    engine-stress)   target="nxt_engine_stress_tests";   prefix="engine_stress" ;;
    assets)          target="nxt_assets_tests";          prefix="assets" ;;
    sandbox)         target="nxt_sandbox_tests";         prefix="sandbox" ;;
    *)
        echo "Unknown module: $module" >&2
        usage >&2
        exit 2
        ;;
esac

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
build_dir="$repo_root/build/gcc"

if [[ ! -f "$build_dir/CMakeCache.txt" ]]; then
    echo "Build directory is not configured: $build_dir" >&2
    echo "Run first: cmake --preset gcc" >&2
    exit 1
fi

cd "$repo_root"

jobs="$(nproc 2>/dev/null || echo 1)"
cmake --build --preset gcc-debug --target "$target" -j "$jobs"
ctest --test-dir "$build_dir" -R "^${prefix}::" --output-on-failure
