# Implemented behavior and boundaries

## Mission management

CDH starts in BOOT. Its first health packet changes BOOT to NOMINAL, followed
immediately by the health rule check. EPS or payload reception alone does not
leave BOOT. CDH caches the last EPS, health and payload packet independently;
STATUS, EPS and BEACON read those caches without initiating sensor reads. Its
recent history retains the last 120 labeled subsystem packets.

| Trigger | Comparison | Result |
|---|---|---|
| 3V3 rail valid and low | V < 3.0 | SAFE and payload OFF on entry |
| 5V rail valid and low | V < 4.5 | SAFE and payload OFF on entry |
| 12V rail valid and low | V < 10.8 | SAFE and payload OFF on entry |
| Memory | used % > 90 | SAFE and payload OFF on entry |
| One-minute load | load > 4.0 | SAFE and payload OFF on entry |

Equality is permitted at all thresholds. Invalid rails are skipped, matching the
source. There is no automatic recovery, stale-data fault, temperature trip,
battery state or electrical rail switching. Healthy packets do not clear SAFE.
MODE_NOMINAL changes the mode immediately; a later unhealthy packet can retrip.

| CDH command | Code | Behavior |
|---|---:|---|
| NOOP | 0 | Additional cFS liveness command |
| STATUS | 1 | Cached mission status, command count, mode changes, uptime, cache ages and rail summary |
| BEACON | 2 | M/MEM/LOAD/PL/V3/V5/V12/W/T ASCII summary; no modem transmission |
| MODE_SAFE | 3 | SAFE and payload OFF, including an OFF request when already SAFE |
| MODE_NOMINAL | 4 | Set NOMINAL; leave payload state unchanged |
| PAYLOAD_ON | 5 | Reject in SAFE; otherwise route ON, including in BOOT |
| PAYLOAD_OFF | 6 | Route OFF in any mode |
| EPS | 7 | Cached total and rail V/A, or no-data error |
| HELP | 8 | Return mission command names |
| SEND_BEACON | 9 | Route cached beacon to fs_comms for one UART/SBD session; no retry |

Each transition into SAFE also requests one beacon. MODE_SAFE while already SAFE
does not request another. The UART/SBD implementation, capture files, busy/drop
semantics and power coupling are documented in `../sentinelbio_rockblock/README.md`.

Every decoded CDH command increments its counter, including unknown function
codes and SAFE rejections. Wire packets failing size/MID/checksum validation are
transport errors, not executed commands. Command responses are delivered over
UDP to the requesting ground socket and as typed reply telemetry. Commands sent
directly to another app are acknowledged as routed, not as executed. Check its
telemetry to confirm input/operation acceptance; invalid simulation inputs are
rejected within the receiving app. CDH's payload ACK similarly confirms Software
Bus routing, replacing the old synchronous Python socket acknowledgement.

## EPS

Acquisition runs approximately once per wall-clock second, independently of
command traffic. It feeds both typed Software Bus telemetry and the latest TCP
snapshot. Each TCP client receives the cached snapshot on its own one-second
cadence, with no sensor read triggered by a new connection.

The NOS3 hardware model adds a provisional OBC startup load for the configured
startup interval, then switches to its nominal OBC load. `fs_payload` shares its
ON/OFF state with the model so payload power can affect the simulated INA219
current. The default ON state adds a provisional 0.10 A on 5 V for active payload
processing. The four physical payload-module loads are configured but disabled in
the default profile; enabling them is a separate calibration step.

| Rail | Existing NOS3 bus/address | Physical Portenta bus/address |
|---|---|---|
| 3V3 | i2c_3 / 0x44 | /dev/i2c-2 / 0x40 |
| 5V | i2c_2 / 0x41 | /dev/i2c-1 / 0x40 |
| 12V | i2c_1 / 0x40 | /dev/i2c-3 / 0x40 |

The NOS3 map deliberately follows your working simulator. Physical wiring follows
the extracted eps.py. Calibration is 4096; current is signed 100 microamps per
register bit, bus voltage is 4 mV per code. The existing simulator is not replaced.
The new app retains sensor configuration recovery (0x399f); the first sample after
rewriting config/calibration is invalid until a later conversion. It also checks
conversion-ready/overflow flags, as the working NOS3 EPS does. The extracted Python
service did not perform these checks; this is an explicit retained difference.

Power is signed V×I, rather than an unsigned INA219 power register or truncated
whole-milliamp product. V has four decimal places; I/P have five. Total sums valid
rail powers. A failed rail has Ok=0 in the typed packet and null V/I/P plus an error
string in JSON; an all-failed total is 0. A healthy zero reading is distinguishable
from a failed read. Fixed-size typed error strings are limited to 79 characters.

## Health and payload

Health defaults to controlled Portenta-like inputs in simulation; it does not
report VM/container health as if it were the OBC. SET_INPUT updates the complete
health input record; RESET_INPUT restores defaults. Values persist and are sampled
every five seconds. Simulated uptime advances from the injected value. Temperature
can be valid with max/average/count or absent. Linux mode reads the same categories
as health.py: uptime, hostname, load 1/5/15 min, memory kB/%, disk bytes/% and thermal
zones. Health errors skip that acquisition instead of publishing fabricated values.

Payload starts OFF. OFF emits a heartbeat each second without advancing sample
index. ON emits the source's 400–700 nm sinusoidal wavelength sweep, Gaussian
spectral feature at 550 nm with width 25 nm, and Gaussian noise (mean 50, sigma 5),
then advances the sample index. OFF/ON preserves the index. STATUS produces a
separate reply with current power and sample count. ON/OFF are codes 1/2, STATUS 3.
The C PRNG is seeded with FS_PAYLOAD_SEED (default 1); the distribution/formula is
preserved, but samples are not identical to Python random.gauss's sequence.
The payload does not electrically load or switch an EPS rail; neither does the
extracted synthetic payload service.

## Execution and transport differences

All app state has one task owner. No blocking TCP client can hold up EPS sampling.
The TCP exporter has eight client slots and bounded output, drops stalled partial
frames after two seconds, and sends nothing until the first sample. The Python
server could briefly send an empty startup cache and created unlimited threads.
Socket readiness is serviced frequently between samples. Typed internal telemetry
publishes once per acquisition; CDH need not receive repeated TCP copies.

Application timestamps and schedules use Linux real/monotonic clocks to retain
the extracted programs' wall-clock behavior. cFE headers use cFE time. The NOS3
time driver remains necessary for nos-linux support. This is not a fast-forward
simulation-time scheduling implementation.

Beacon fields and quantities are preserved; floating-point number spelling and
JSON whitespace can differ. CDH local ground ingress/egress remains direct UDP
CCSDS. The additional RockBLOCK simulator receives SEND_BEACON/SAFE snapshots
through UART and simulates an SBD session to a local capture file. modem.py remains
a standalone hardware diagnostic and is not launched. Raw cFE core telemetry is not automatically exported by the five-app
profile; the supplied ground dictionary covers FlatSat telemetry and replies.
