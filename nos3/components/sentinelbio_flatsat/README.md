# Sentinel Bio FlatSat cFS representation

This component contains five loadable cFS applications built for the cFE/OSAL/PSP
sources in this repository. The dedicated profile builds and loads only these
mission apps. The custom EPS and RockBLOCK models provide simulated I2C and UART hardware.

| cFS module | Entry point | Implemented responsibility |
|---|---|---|
| `fs_cdh.so` | `FS_CDH_AppMain` | BOOT/NOMINAL/SAFE, subsystem caches, bounded 120-packet history, autonomy, command routing, status and beacon formatting, ground ingress/egress |
| `fs_eps.so` | `FS_EPS_AppMain` | Three INA219 rail reads, per-rail validity, signed current, V×I power and total, 1 s typed telemetry and cached TCP JSON on 9002 |
| `fs_health.so` | `FS_HEALTH_AppMain` | 5 s OBC health acquisition from controlled inputs or Linux `/proc`, filesystem and thermal readings |
| `fs_payload.so` | `FS_PAYLOAD_AppMain` | Initially OFF, 1 s heartbeat or synthetic spectrum, ON/OFF/STATUS, persistent sample index |
| `fs_comms.so` | `FS_COMMS_AppMain` | UART2 modem state machine, command-triggered and SAFE-entry beacons; no periodic send or outbox |

For RockBLOCK installation, captures, protocol boundaries and tests, see
`../sentinelbio_rockblock/README.md`. `SEND_BEACON` routes one current beacon to
fs_comms; COMMS_REPLY reports its eventual session outcome. The original BEACON
command remains a format-only query. SAFE entry attempts one beacon. There is no
automatic retry or queue; a request received while busy is dropped with a reply.

These replace the Python flight processes. The original extracted Python files
in `reference/` are regression oracles; they are not launched as flight software.
The legacy web dashboard is optional ground software.

## Quick native checkout

From the repository's **`nos3` directory** on Linux with GCC, Make, CMake 3.10–3.x
and Python 3 installed:

```sh
make flatsat-native
make flatsat-test
```

The integration test launches a real cFE process, loads all four `.so` modules,
uses native simulated EPS inputs, checks Software Bus/UDP/TCP behavior and starts
the optional bridge with the original dashboard. It stops its own test processes
on completion. Keep ports 5010–5012, 9000–9002, 9090, 9100 and 8080 free.

For an interactive native run:

```sh
components/sentinelbio_flatsat/tools/run_native.sh
```

In another terminal, still under `nos3`:

```sh
python3 components/sentinelbio_flatsat/tools/ground.py cmd STATUS
python3 components/sentinelbio_flatsat/tools/ground.py cmd PAYLOAD_ON
python3 components/sentinelbio_flatsat/tools/ground.py cmd BEACON
python3 components/sentinelbio_flatsat/tools/ground.py health --memory 95
# Wait up to 5 seconds for the next health acquisition.
python3 components/sentinelbio_flatsat/tools/ground.py cmd STATUS
```

To recover, reset the unhealthy input, allow a healthy packet to arrive, then
command MODE_NOMINAL. Healthy data alone intentionally leaves SAFE latched.

```sh
python3 components/sentinelbio_flatsat/tools/ground.py reset health
# Wait up to 5 seconds.
python3 components/sentinelbio_flatsat/tools/ground.py cmd MODE_NOMINAL
```

Native EPS fault injection is available with `ground.py eps --v5 4.4`, or
`ground.py eps --failed-rail 0` (0=3V3, 1=5V, 2=12V). `ground.py reset eps`
restores native nominal inputs. Injection changes acquisition inputs; CDH still
receives actual EPS packets through the Software Bus. EPS SET_INPUT is accepted
only when the EPS backend is `sim`; it cannot replace NOS3 or physical readings.

## Dedicated NOS3 run

Stop an old NOS3 launch first using its own stop command. The new launcher manages
only the isolated FlatSat compose project; it does not silently terminate other
NOS3 processes or alter your working launch script.

```sh
make flatsat-build
make flatsat-sim
make flatsat-start
components/sentinelbio_flatsat/tools/launch.sh logs
```

The build targets use the repository's NOS3 Docker image (override `FS_NOS_IMAGE`
if needed). If already inside the prepared NOS3 build container, run
`tools/build.sh nos3` using the full component-relative path instead.

The FlatSat-specific EPS inputs are editable in `cfg/flatsat/eps-simulator.xml`.
After changing them, stop and start this profile to reload the simulator.

The simulator's rail `current-amps` values are additive to a time-varying OBC
startup/nominal profile and future RockBLOCK loads. The current profile uses a
15-second provisional OBC startup profile, then nominal operation. Payload ON/OFF
state is shared from `fs_payload` to the EPS simulator, with a provisional 0.10 A
5 V active-payload baseline. The dosimeter,
accelerometer, magnetometer, and ZES board load terms are configured but disabled
by default with `payload-load-modules-enabled=false` until the physical load modules
are ready. RockBLOCK is reserved for the future radio simulator and starts in
`off` mode.

The runtime starts NOS Engine, the custom EPS and RockBLOCK simulators, FSW and
NOS time driver. Only `time`, `sentinelbio_flatsat_eps_sim`, and
`sentinelbio_rockblock_sim` appear in the filtered simulator XML. It does not start
42, stock mission components, CryptoLib, OnAIR, the stock generic radio,
terminals, or Python flight services. cFE core services remain; HWLIB
is loaded only for the NOS3 I2C backend. SCH is omitted: each app owns its bounded
periodic acquisition loop, so no stock scheduler entries can fire.

The compose subnet defaults to `172.31.77.0/24`; its host gateway receives ground
UDP telemetry. Change the subnet/gateway and `FS_GROUND_IP` together if necessary.
On a Linux Docker host, use `ground.py tlm --bind 0.0.0.0` for a telemetry monitor.
Commands go to the published localhost UDP 5010. Stop with `make flatsat-stop`.

The native build and integration tests have run in this implementation environment.
The NOS3 Docker build and launch need verification in the prepared NOS3 VM: this
environment does not have Docker or the NOS Engine SDK. Do not interpret the
native simulated EPS test as an end-to-end NOS I2C test.

## Optional existing dashboard

For native mode:

```sh
python3 components/sentinelbio_flatsat/tools/legacy_gateway.py
```

In another terminal:

```sh
python3 components/sentinelbio_flatsat/reference/groundstation.py
```

Open `http://127.0.0.1:8080`. For the Docker run, start the bridge with
`--bind 0.0.0.0` so it can receive the FSW's UDP packets. The bridge forwards the
CDH JSON stream on TCP 9090 and text commands on TCP 9100. It also exports raw
health/payload telemetry on 9000/9001. EPS TCP 9002 comes from `fs_eps` itself.
There is no direct legacy payload command server on 9011: use CDH PAYLOAD_ON/OFF
or the new cFS payload command definitions. The bridge owns no autonomy.

## Source and interface locations

* `fsw/cfs/`: application entry points, timers, Software Bus and ground I/O.
* `fsw/shared/fs_interface.h`: message IDs, command codes, packed payloads and units.
* `fsw/shared/fs_core.c`: mission state transitions, cache, spectrum and JSON formatting.
* `fsw/shared/fs_eps_tcp.c`: bounded nonblocking EPS TCP compatibility exporter.
* `tools/fs_protocol.py`: ground encoder/decoder; ABI verified against C in tests.
* `gsw/`: COSMOS command/telemetry definitions and exact field offsets.
* `nos3/cfg/flatsat/`: launch composition, toolchain and hardware service template.

See `BEHAVIOR.md` for exact behavior and deliberate differences,
`PORTENTA.md` for build/deployment configuration, and `VALIDATION.md` for evidence
and remaining verification. Generated configs live under `cfg/flatsat/generated`;
FSW and simulator builds use separate `build-flatsat-*` directories. The stock
`cfg/build`, EPS component and launch scripts are untouched.
