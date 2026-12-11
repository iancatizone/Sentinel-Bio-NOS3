# SJSU NOS3 architecture note

This note traces the generic magnetometer in the stock NOS3 reference mission, `SBP-NOS3-BL-01`. See the [baseline versions](../../evidence/baseline-versions.txt) and the [reference mission architecture](../architecture/native-architecture.md) for the recorded setup.

## From 42 to magnetometer telemetry

1. The [simulator configuration](../../nos3/cfg/sims/nos3-simulator.xml) connects the magnetometer model to the 42 socket at `fortytwo:4234` for spacecraft 0. The [42 data provider](../../nos3/components/generic_mag/sim/src/generic_mag_42_data_provider.cpp) wraps the latest 42 data point. The [magnetometer data point](../../nos3/components/generic_mag/sim/src/generic_mag_data_point.cpp) reads the three `SC[0].MAG[n].Field` values.
2. The [hardware model](../../nos3/components/generic_mag/sim/src/generic_mag_hardware_model.cpp) registers a simulated device on NOS Engine bus `spi_2`, chip select 2. It formats the sensor response when the cFS driver reads the device through HWLIB.
3. The [scheduler message table](../../nos3/cfg/nos3_defs/tables/sch_def_msgtbl.c) supplies separate requests for housekeeping and device data. When enabled, the [magnetometer app](../../nos3/components/generic_mag/fsw/cfs/src/generic_mag_app.c) calls the [driver](../../nos3/components/generic_mag/fsw/shared/generic_mag_device.c), which selects the chip and reads over SPI. The app publishes timestamped device telemetry on the cFS Software Bus after a successful read. Housekeeping reports counters and device state.
4. The [Telemetry Output subscription table](../../nos3/cfg/nos3_defs/tables/to_lab_sub.c) includes both magnetometer packets for forwarding to the ground system.

The build selects `generic_mag` via the [cFS target list](../../nos3/cfg/nos3_defs/targets.cmake) and loads it via the [startup script](../../nos3/cfg/nos3_defs/cpu1_cfe_es_startup.scr). The [NOS3 toolchain](../../nos3/cfg/nos3_defs/toolchain-amd64-nos3.cmake) selects the `nos-linux` PSP, which makes the [HWLIB build](../../nos3/fsw/apps/hwlib/CMakeLists.txt) link the simulated transport. Separate NOS Engine time and hardware bus configuration is in the [engine server config](../../nos3/cfg/sims/nos_engine_server_config.json).

## Sentinel-Bio+ FlatSat

The [dedicated FlatSat profile](../flatsat/install-and-run.md) starts its own ADCS bench simulator. The simulator supplies the magnetometer and other sensor inputs used by `fs_adcs`, with its bench environment configured in [adcs-bench.json](../../nos3/cfg/flatsat/adcs-bench.json). See the [ADCS architecture](../architecture/ADCS_Architecture.md) for the controller and sensor design.
