#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")" && pwd)"
mkdir -p "$root/build-kylin"
cd "$root/build-kylin"
qmake_bin="qmake"
if [[ -v QMAKE ]]; then qmake_bin="$QMAKE"; fi
"$qmake_bin" "$root/SmartFillHMI.pro" -spec linux-g++ "CONFIG+=release"
make -j4
echo "Built: $root/build-kylin/bin/SmartFillHMI"
