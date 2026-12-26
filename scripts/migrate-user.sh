#!/bin/bash
# Migrate the recognized 0.1.0 installation, retaining the private layout and previous opt-ins.
# No arguments. The shared installer refuses mixed installations and restores files on failure.
set -euo pipefail
cd "$(dirname "$0")/.."
exec /usr/bin/python3 -I scripts/manage-install.py migrate
