#!/bin/bash
# Activate the installed Debian package for this account. No arguments. Fail if unavailable.
set -euo pipefail
exec /usr/bin/kworkspacerecall enable
