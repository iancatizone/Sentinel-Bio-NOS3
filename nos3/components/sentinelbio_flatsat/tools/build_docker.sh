#!/usr/bin/env bash
set -euo pipefail
TOOLS=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
NOS=$(cd "$TOOLS/../../.." && pwd)
ACTION=${1:-fsw}
python3 "$TOOLS/configure.py" --target nos3
COMMON=(--rm --user "$(id -u):$(id -g)" -v "$NOS:$NOS" -w "$NOS" -e "FS_BUILD_JOBS=${FS_BUILD_JOBS:-4}")
IMAGE=${FS_NOS_IMAGE:-ivvitc/nos3-64:20261021}
case "$ACTION" in
 fsw) docker run "${COMMON[@]}" "$IMAGE" bash components/sentinelbio_flatsat/tools/build.sh nos3 ;;
 sim) docker run "${COMMON[@]}" "$IMAGE" bash -c 'set -e; cmake -S sims -B sims/build-flatsat -DFS_FLATSAT_ONLY=ON; cmake --build sims/build-flatsat --target install -j "${FS_BUILD_JOBS:-4}"' ;;
 *) echo "Usage: $0 [fsw|sim]" >&2; exit 1 ;;
esac
