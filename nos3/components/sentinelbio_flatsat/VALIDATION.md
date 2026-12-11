# Validation evidence

RockBLOCK/fs_comms extension: all five native cFS apps compile with warnings as
errors. Eleven existing unit/profile tests and eleven native integration checks
pass after adding the fifth app. A separate real-cFE/PTy test verifies explicit
SEND_BEACON, exact beacon payload reception, busy rejection, completion telemetry,
no periodic beacon, and one beacon per commanded/autonomous SAFE entry. The modem
protocol test covers input fragmentation, 120/340-byte limits, delayed sessions,
network/antenna failure, absent power, and parser recovery. The fs_comms HWLIB
branch passes a syntax check against repository headers. NOS Engine SDK UART
link/run, physical UART and actual satellite network acceptance remain unverified.
See components/sentinelbio_rockblock/README.md for current operation. The older
four-app results below describe the initial baseline, before this extension.

Implementation baseline: Sentinel-Bio-NOS3 commit
`b1535501122c0cb2dfc29d64cfedfdc3a40757d6` from the supplied GitHub repository.
The extracted OBC Python files are preserved in `reference/`.

## Performed

* Built cFE, POSIX OSAL, pc-linux PSP and all four real application modules from
  the repository's sources with GCC 14.2 and CMake 3.31. New app code compiles with
  `-Wall -Wextra -Werror`. Framework flags retain `-Wall`; extra warnings are not
  imposed on unrelated upstream framework code.
* The NOS3 acquisition branch also passes a compile-only check against the
  repository HWLIB headers, with the upstream libsocketcan header supplied. This
  is not a NOS Engine link/run check.
* Eleven regression/profile tests pass: C/Python packed structure sizes, checksums,
  EPS and health threshold boundaries versus original CDH functions, startup
  order, SAFE latching/override, cached status/beacon quantities, bounded history,
  payload OFF/ON/index/spectrum, all 5,544 valid recorded EPS packet quantities,
  exclusive profile generation, reserved-ID checks and ground layout consistency.
* Eleven end-to-end checks pass in a real cFE process: OPERATIONAL startup and cache,
  all subsystem telemetry decode, EPS TCP stream, SAFE payload OFF/ON rejection,
  EPS undervoltage and recovery latching, invalid-rail semantics, health fault
  injection/reset, malformed-command rejection, direct payload STATUS, the original dashboard and BEACON
  command, and a startup log showing exactly four loaded mission applications.

The archived fixture excludes one corrupt line containing NUL bytes at original
eps.log line 1044. Parsed numeric values are compared rather than JSON whitespace
or floating-point spelling. Arbitrary Python/C floating-point ties and random
payload sample sequence equivalence are not established by this corpus.

## Not performed

* Full NOS3 SDK build/launch: this environment lacks the NOS Engine development
  package and Docker. An attempted NOS3 configure stops at `find_package(NOSENGINE)`;
  it does not establish or disprove a working NOS3 I2C run. The new code reuses the
  existing model and its bus/address mapping, but that connection requires VM testing.
* COSMOS UI loading of generated dictionaries.
* AArch64 cross-build, Portenta service installation or hardware acceptance.
* Iridium/RockBLOCK link simulation, orbital dynamics, electrical payload loading,
  or simulation-time fast-forward behavior.

## Reproduce

From `nos3`, use `make flatsat-native` then `make flatsat-test`. Standalone commands:

```sh
python3 -m unittest discover -s components/sentinelbio_flatsat/tests -v
python3 components/sentinelbio_flatsat/tests/integration_native.py --report /tmp/flatsat-result.json
```

The integration script also saves a cFE runtime log beside the requested report.
Its native EPS backend is deliberately synthetic; the separate NOS3 acceptance
step is `make flatsat-build`, `make flatsat-sim`, `make flatsat-start`, then confirm
three valid real simulator readings on TCP 9002 and in CDH's EPS/STATUS commands.
Use `cfg/flatsat/eps-simulator.xml` physical inputs to exercise undervoltage there;
`ground.py eps` injection is intentionally rejected by the NOS3 acquisition backend.
