# Sentinel Bio FlatSat ADCS Dashboard

This update adds an ADCS panel to the existing FlatSat Ground Station dashboard. It uses the `sentinelbio.adcs.v1` packets that the ADCS extension already sends through C&DH and the legacy gateway.

## Install

Unzip the update and run the installer with Python 3 and `patch` available on the NOS3 machine.

```sh
python3 SentinelBio_FlatSat_ADCS_Dashboard/install.py /path/to/github-nos3
```

Add `--check` to verify that the patch matches your checkout. The installer prints the path of the backup it makes before updating `components/sentinelbio_flatsat/reference/groundstation.py`.

Restart the ground station dashboard from the NOS3 checkout, then refresh [the dashboard](http://127.0.0.1:8080). This update requires only a dashboard restart.

```sh
python3 components/sentinelbio_flatsat/reference/groundstation.py
```

The dashboard uses the running legacy gateway. If you launch the gateway manually, use `python3 components/sentinelbio_flatsat/tools/legacy_gateway.py` for native FlatSat or add `--bind 0.0.0.0` on the Linux Docker host.

## Read the ADCS panel

The panel shows the ADCS mode, body-frame magnetometer and gyro readings, Sun vector, WGS84 position, body-to-ECEF attitude estimate, and magnetorquer dipole, signed PWM and current. Expand **Packet diagnostics** for the sample time, sequence, cycle timing and blanking intervals.

**Waiting for ADCS telemetry** appears until the first packet arrives. The panel marks telemetry stale after 2.5 seconds without a packet and clears the live values until the stream resumes. Invalid measurements display **Unavailable**. ADCS mode is shown independently of the mission mode at the top of the dashboard.
