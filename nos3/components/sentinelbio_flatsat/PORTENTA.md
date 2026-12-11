# Portenta X8 Linux build/deployment configuration

The port targets the X8's Linux A53/AArch64 userspace with the repository's pc-linux
PSP and POSIX OSAL. It does not target the M4 core or upload firmware. The supplied
files are a cross-build/deployment configuration; a target binary has not been
built or tested on physical hardware in this environment.

## Cross-build

Use a Linux AArch64 toolchain and sysroot matching the installed Portenta Linux
image/glibc. From `nos3`, for example:

```sh
export FS_PORTENTA_CC=/path/to/toolchain/bin/aarch64-linux-gnu-gcc
export FS_PORTENTA_CXX=/path/to/toolchain/bin/aarch64-linux-gnu-g++
export FS_PORTENTA_SYSROOT=/path/to/portenta/sysroot
components/sentinelbio_flatsat/tools/build.sh portenta
python3 components/sentinelbio_flatsat/tools/package_portenta.py /tmp/sentinelbio-portenta.tar.gz
```

Actual compiler/sysroot paths must be supplied; the extracted Dockerfiles do not
identify them. The toolchain is in `cfg/flatsat/toolchain-aarch64-portenta.cmake`.
The resulting startup list includes only the four FlatSat applications, without
NOS Engine, HWLIB, 42, scheduler or simulator dependencies. Backend defaults are
Linux EPS I2C and Linux OBC health. Dynamic libraries required by the cross-built
cFE executable must be present on the target; inspect the binary/toolchain before
deploying. The archive contains the cpu1 tree and service template, not a Linux
image or system libraries.

## Deployment layout

| Path on target | Contents |
|---|---|
| `/opt/sentinelbio/cpu1/core-cpu1` | Cross-built cFE executable |
| `/opt/sentinelbio/cpu1/cf/` | Four modules and cfe_es_startup.scr |
| `/var/log/sentinelbio/` | CDH and subsystem JSON logs |
| `/etc/systemd/system/sentinelbio-flatsat.service` | Template supplied in cfg/flatsat |

The template assumes a `flatsat` service account with access to the `i2c` group and
write access to the working tree and log directory. Adjust the account/group to
the actual image. The pc-linux PSP creates its own runtime files relative to the
working directory. Its host timer/queue setup must be supported by the target
kernel. It ran unprivileged in the native checkout; this does not establish the
Portenta kernel's capabilities.

Before enabling it, identify and stop the existing Python flight containers or
services so they do not share INA219 access or bind the same ports. Their deployment
names were not in the extracted files, so no guessed `docker stop` or service names
are embedded here. Retain the existing deployment as a rollback point.

The service is installed/enabled manually after copying the archive and reviewing
the user, groups, paths and sysroot compatibility. No tool in this component
connects to the Portenta or installs/starts the service automatically.

## Hardware acceptance

Compare the port against the original programs on the same inputs: all three
rail readings and failure validity, Linux health quantities, payload ON/OFF/index,
BOOT/NOMINAL/SAFE, source threshold boundaries, and text command meanings. Check
I2C bus numbering against the running image. The native loopback tests do not
establish hardware equivalence or electrical fidelity.
