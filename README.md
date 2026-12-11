# Sentinel-Bio+ NOS3

This repository contains the NOS3 digital FlatSat used for Sentinel-Bio+ development at San José State University.

## Install and run the FlatSat

Start with the [FlatSat installation and run guide](docs/flatsat/install-and-run.md). It covers downloading the `nos3/` folder or cloning the repository, building flight software and simulators, launching the Docker Compose stack, and checking telemetry and commands from the ground tools.

The FlatSat runs one cFS process with C&DH, EPS, health, payload, communications, and ADCS apps. Docker Compose starts that process alongside NOS Engine, the EPS, RockBLOCK, and ADCS simulators, and the NOS time driver. The ground CLI, optional gateway, and web dashboard run directly on the Linux host. Stock NOS3 launches using 42 and COSMOS have their own procedure.

## Project documentation

| Topic | Reference |
|---|---|
| FlatSat commands and behavior | [Behavior](nos3/components/sentinelbio_flatsat/BEHAVIOR.md) and [ground packet definitions](nos3/components/sentinelbio_flatsat/gsw/README.md) |
| ADCS | [Architecture](docs/architecture/ADCS_Architecture.md) and [dashboard walkthrough](nos3/components/sentinelbio_flatsat/Digital_FlatSat_Usage.txt) |
| Communications | [RockBLOCK simulator and beacon path](nos3/components/sentinelbio_rockblock/README.md) |
| Stock NOS3 reference (BL-01) | [Build and run](docs/baseline/baseline-build-run.md), [architecture](docs/architecture/native-architecture.md), and [versions](evidence/baseline-versions.txt) |
| Earlier COSMOS EPS integration (BL-02) | [Component notes](docs/sprint4/eps-component.md), [interface definition](docs/interfaces/eps-interface-definition.md), and [checkout record](evidence/test-records/2026-11-20-sentinelbio-eps-checkout.md) |
| Verification | [Requirements mapping](docs/requirements/README.md), [test records](evidence/test-records/), and [baseline configuration control](docs/baseline/config-control.md) |

The simulator source and vendored dependencies are under [`nos3/`](nos3/). Project procedures, architecture notes, and test records are under [`docs/`](docs/) and [`evidence/`](evidence/). See the [NOS3 license](nos3/LICENSE).
