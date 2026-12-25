#!/bin/bash
# Check project formatting and the selected Clang-Tidy rules. Optional extra arguments go to Clang-Tidy.
# Run after a build so compile_commands.json and generated moc includes exist.
set -euo pipefail
cd "$(dirname "$0")/.."
clang-format-21 --dry-run -Werror src/*/*.cpp src/*/*.h tests/*.cpp
clang-tidy-21 -p builddir "$@" src/*/*.cpp tests/*.cpp
