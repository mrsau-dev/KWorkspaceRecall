#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Delegate to the installed account manager. Never remove a checkout or the user's saved data.
set -euo pipefail
exec /usr/bin/kworkspacerecall uninstall
