#!/usr/bin/env bash
set -euo pipefail
TOOLS=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
export FS_NOS_ROOT=$(cd "$TOOLS/../../.." && pwd)
ACTION=${1:-up}
case "$ACTION" in
  up)
    test -x "$FS_NOS_ROOT/fsw/build-flatsat-nos3/exe/cpu1/core-cpu1" || { echo "Build the FlatSat NOS3 FSW first (tools/build.sh nos3)." >&2; exit 1; }
    test -x "$FS_NOS_ROOT/sims/build-flatsat/bin/nos3-single-simulator" || { echo "Build NOS3 simulators first (make flatsat-sim)." >&2; exit 1; }
    test -f "$FS_NOS_ROOT/sims/build-flatsat/lib/libsentinelbio_flatsat_eps_sim.so" || { echo "Sentinel Bio EPS simulator library is missing." >&2; exit 1; }
    test -f "$FS_NOS_ROOT/sims/build-flatsat/lib/libsentinelbio_rockblock_sim.so" || { echo "RockBLOCK simulator library is missing; run make flatsat-sim." >&2; exit 1; }
    test -f "$FS_NOS_ROOT/fsw/build-flatsat-nos3/exe/cpu1/cf/fs_comms.so" || { echo "fs_comms is missing; run make flatsat-build." >&2; exit 1; }
    # Sentinel Bio ADCS
    test -f "$FS_NOS_ROOT/fsw/build-flatsat-nos3/exe/cpu1/cf/fs_adcs.so" || { echo "fs_adcs is missing. Run make flatsat-build." >&2; exit 1; }
    python3 "$TOOLS/configure.py" --target nos3
    docker compose -f "$FS_NOS_ROOT/cfg/flatsat/compose.yaml" up -d
    ;;
  down|logs|ps) docker compose -f "$FS_NOS_ROOT/cfg/flatsat/compose.yaml" "$ACTION" ;;
  *) echo "Usage: $0 [up|down|logs|ps]" >&2; exit 1 ;;
esac
