#!/bin/bash
# Migrate a recognized user install to the installed package. No arguments. Refuse unknown files.
set -euo pipefail
exec /usr/bin/kworkspacerecall migrate
