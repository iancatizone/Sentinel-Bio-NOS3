#!/usr/bin/env bash
set -euo pipefail
TOOLS=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
NOS=$(cd "$TOOLS/../../.." && pwd)
TARGET=${1:-nos3}
python3 "$TOOLS/configure.py" --target "$TARGET"
CMAKE=${CMAKE:-cmake}
mkdir -p "$NOS/fsw/build-flatsat-$TARGET/tables/staging"
"$CMAKE" -S "$NOS/fsw/cfe" -B "$NOS/fsw/build-flatsat-$TARGET" \
  -DMISSIONCONFIG="../cfg/flatsat/generated/$TARGET/nos3" \
  -DMISSION_DEFS="$NOS/cfg/flatsat/generated/$TARGET/nos3_defs" \
  -DCMAKE_INSTALL_PREFIX="$NOS/fsw/build-flatsat-$TARGET/exe"
"$CMAKE" --build "$NOS/fsw/build-flatsat-$TARGET" --target mission-install -j "${FS_BUILD_JOBS:-4}"
