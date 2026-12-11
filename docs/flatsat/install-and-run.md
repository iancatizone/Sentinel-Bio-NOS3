# Install and run the Sentinel-Bio+ digital FlatSat

## 1. Prepare a Linux host

Use an x86-64 Ubuntu host or VM with Bash, Python 3.9 or later, and a local Docker Engine with the Compose v2 plugin. The host also needs Git for the clone option or an archive extractor for the ZIP option. The build tools and NOS Engine SDK come with the NOS3 Docker image. If you use a VM, run the commands and ground tools inside the VM on its Linux filesystem.

Follow the [Docker Engine setup for Ubuntu](https://docs.docker.com/engine/install/ubuntu/). Verify that your user can run Docker commands and pull the NOS3 image.

```sh
python3 --version
docker info
docker compose version
docker pull ivvitc/nos3-64:20261021
```

## 2. Get the source

Choose one download method.

- **Download.** Use **Code → Download ZIP** on the [repository home page](https://github.com/iancatizone/Sentinel-Bio-NOS3), extract the archive, then open a terminal in its `nos3/` folder. You can also copy just the full `nos3/` folder out of the extracted archive.
- **Clone.** Run these commands and stay in `nos3/` for the rest of this guide.

  ```sh
  git clone --depth 1 https://github.com/iancatizone/Sentinel-Bio-NOS3.git
  cd Sentinel-Bio-NOS3/nos3
  ```

Keep the full folder structure in a writable path without spaces. This repository includes the FlatSat source dependencies under `nos3/`, so the download works without Git metadata or a submodule step.

## 3. Build and start

If a FlatSat stack is already running, stop it from the checkout that launched it. Before the first build in a downloaded or moved copy, set aside the bundled FlatSat CMake build directories. Their caches and executables can contain absolute paths from the machine that built them. Run this block once in the new copy to move them to a backup directory beside `nos3/`.

```bash
(
  set -e
  flatsat_backup=$(mktemp -d ../flatsat-build-backup.XXXXXX)
  mkdir -p "$flatsat_backup/fsw" "$flatsat_backup/sims"
  for build_dir in fsw/build-flatsat-nos3 sims/build-flatsat; do
    if [ -d "$build_dir" ]; then
      mv -- "$build_dir" "$flatsat_backup/${build_dir%/*}/"
    fi
  done
  printf 'Previous builds moved to %s\n' "$flatsat_backup"
)
```

Build the cFS software and NOS3 simulators. Invoke the scripts with `bash` so the same commands work when the downloaded files have no executable bit.

```bash
tools=components/sentinelbio_flatsat/tools
bash "$tools/build_docker.sh" fsw &&
bash "$tools/build_docker.sh" sim &&
bash "$tools/launch.sh" up
```

Both build commands regenerate the FlatSat profile from `cfg/flatsat/`. The launch command starts six Compose services.

| Service | Role |
|---|---|
| `engine` | NOS Engine server for simulated hardware and time messaging |
| `eps-sim` | INA219 rail model over simulated I²C |
| `rockblock` | RockBLOCK modem model over simulated UART |
| `adcs-sim` | ADCS bench sensors and magnetorquer model |
| `fsw` | One cFS instance with `fs_cdh`, `fs_eps`, `fs_health`, `fs_payload`, `fs_comms`, and `fs_adcs` |
| `time` | NOS time driver |

Use `bash components/sentinelbio_flatsat/tools/launch.sh ps` to check that all six services are running. The engine and ADCS simulator have health checks and should show as healthy. The launch runs headless with the host-side ground tools below.

## 4. Verify commands and telemetry

Run these checkout commands on the Linux host.

```sh
python3 components/sentinelbio_flatsat/tools/ground.py cmd NOOP
python3 components/sentinelbio_flatsat/tools/ground.py cmd STATUS
python3 components/sentinelbio_flatsat/tools/ground.py cmd EPS
python3 components/sentinelbio_flatsat/adcs/adcsctl.py packet
```

- **NOOP** should return `ACK: fs_cdh NOOP`.
- **STATUS** should return JSON. With the default bench settings, expect `NOMINAL` and `"last_eps_present": true` once startup telemetry arrives.
- **EPS** should show valid readings near 3.3 V, 5 V, and 12 V and a nonzero total power. Allow a few seconds for the initial INA219 calibration and telemetry.
- **ADCS** should return the latest `sentinelbio.adcs.v1` packet once the bench simulator and flight app are exchanging data.

Use the telemetry monitor to inspect 12 decoded CCSDS packets on host UDP port 5011.

```sh
python3 components/sentinelbio_flatsat/tools/ground.py tlm --bind 0.0.0.0 --count 12
```

For an optional communications check, remove `--count 12` to keep the monitor running, then issue `python3 components/sentinelbio_flatsat/tools/ground.py cmd SEND_BEACON` in a second terminal. The command ACK confirms routing. Look for a successful `COMMS_REPLY` after the simulated session of about five seconds and a new entry in `cfg/flatsat/generated/nos3/sims/rockblock-mo.jsonl`. The modem session runs entirely in simulation.

## 5. Open the optional dashboard

With FlatSat running, start the gateway and dashboard in separate terminals in `nos3/`.

```sh
# Terminal 1: bridge the cFS JSON stream on UDP 5012.
python3 components/sentinelbio_flatsat/tools/legacy_gateway.py --bind 0.0.0.0
```

```sh
# Terminal 2: start the web dashboard.
python3 components/sentinelbio_flatsat/reference/groundstation.py
```

Visit [http://127.0.0.1:8080](http://127.0.0.1:8080) in a browser on the Linux host or inside the VM. The checked-in dashboard already includes the ADCS panel. See the [ADCS walkthrough](../../nos3/components/sentinelbio_flatsat/Digital_FlatSat_Usage.txt) for bench inputs and mode changes after opening the dashboard.

## 6. Stop or troubleshoot

Stop the dashboard and gateway with **Ctrl+C** in their respective terminals. Stop the Compose stack from `nos3/`.

```sh
bash components/sentinelbio_flatsat/tools/launch.sh down
```

| Symptom | What to check |
|---|---|
| Docker daemon permission error | Run `docker info` from the same Linux account and complete the Docker setup for that account. |
| CMake reports a different source or cache directory | Stop the stack, move the two generated build directories as shown in step 3, then rerun both builds. |
| A service exits or is unhealthy | Run `bash components/sentinelbio_flatsat/tools/launch.sh logs`. Check the first error under `engine`, `eps-sim`, `adcs-sim`, `rockblock`, or `fsw` before retrying. |
| Docker reports a port or subnet conflict | Check for a previous FlatSat run or another service using UDP 5010 or TCP 9002, 9200, or 9202. The default Compose network is `172.31.77.0/24` with gateway `172.31.77.1`. If you change the subnet, update the gateway and `FS_GROUND_IP` together. |
| Commands work but the telemetry monitor or dashboard stays empty | Run the ground tools on the same machine as Docker. Use `--bind 0.0.0.0` for the monitor or gateway so it can receive traffic through the Docker bridge. Use a single receiver per UDP port: 5011 for the binary telemetry monitor and 5012 for the dashboard gateway. |

## Native test status

The separate native Linux build and 11 unit and profile tests pass from a clean source export. The native integration test completes its command, telemetry, and dashboard checks before failing its final app-count assertion. The assertion expects five apps, and the current profile also loads `fs_adcs`.
