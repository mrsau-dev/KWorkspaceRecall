#!/bin/bash
# Configure the local SDK, build, run offline tests and fail on Doxygen warnings.
# Use from the repository root. No install or desktop changes are performed.
set -euo pipefail
cmake -S . -B builddir -DSDK="${SDK:-/usr}" "$@"
cmake --build builddir -j "${JOBS:-4}"
ctest --test-dir builddir --output-on-failure
cmake --build builddir --target docs
