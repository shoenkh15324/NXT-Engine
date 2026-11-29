#!/usr/bin/env bash
# ThreadSanitizer on WSL2 needs ASLR disabled to avoid "unexpected memory mapping"
# This wrapper runs the test command under setarch -R

set -euo pipefail

# Detect architecture
ARCH=$(uname -m)

# Run the test command with ASLR disabled
exec setarch "$ARCH" -R "$@"