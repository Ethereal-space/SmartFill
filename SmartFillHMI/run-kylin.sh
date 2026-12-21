#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")" && pwd)"
if [[ ! -v SMARTFILL_DATA_DIR ]]; then export SMARTFILL_DATA_DIR="$root/data-kylin"; fi
mkdir -p "$SMARTFILL_DATA_DIR"
exec "$root/build-kylin/bin/SmartFillHMI" "$@"
