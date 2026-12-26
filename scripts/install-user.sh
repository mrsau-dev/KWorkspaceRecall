#!/bin/bash
# Install or refresh this user's KWin discovery. No arguments or shell plugin paths are consumed.
# A nonzero exit means the ownership checks or the reversible update failed.
set -euo pipefail
cd "$(dirname "$0")/.."
exec /usr/bin/python3 -I scripts/manage-install.py install
