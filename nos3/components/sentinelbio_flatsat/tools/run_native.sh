#!/usr/bin/env bash
set -euo pipefail
TOOLS=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
NOS=$(cd "$TOOLS/../../.." && pwd)
cd "$NOS/fsw/build-flatsat-native/exe/cpu1"
export FS_BIND=${FS_BIND:-127.0.0.1}
export FS_GROUND_IP=${FS_GROUND_IP:-127.0.0.1}
exec ./core-cpu1 -R PO
