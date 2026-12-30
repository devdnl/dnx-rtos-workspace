# Tests on a real board (hardware in the loop)

`tools/hiltest.py` builds the test application, flashes the board by the debug probe, executes tests
in `dsh` of the serial console and checks their `SUMMARY:` lines. Runs on Linux; requires Python 3,
OpenOCD and the toolchain (all are in the Docker image, see below).

## Files of the tests

The tests are the project `hil` of the workspace (`projects/hil`, `make PROJECT=hil ...`), they do
not use the configuration and the application of other projects:

| File | Content |
|------|---------|
| `project.mk` | Makefile of the project (targets of the application) |
| `<board>.ini` | serial port, commands, features of the test station |
| `bsp/<board>.bsp` | configuration of the system (imported to `config/`, not stored in git) |
| `appset/app/` | `initsys` and programs used by the tests (with some diagnostic ones) |
| `romfs/app/`  | units of `initsys`, network configuration, accounts, DNS |
| `tests/` | Lua test scripts executed on the board |

The boards start by `initsys`: drivers of the console and the ROMFS partition are given by
`__OS_INIT_PROG__` of the BSP, other drivers, mounts and services by units of the board:

| Board | Units | Difference |
|-------|-------|------------|
| STM32H747I-DISC1 | `romfs/app/init/` (as `romfs/app/init-stm32h747` of the project `example`) | |
| STM32F746G-DISCO | `romfs/app/init-f746g/` (`--units /etc/init-f746g`) | no `urandom.driver` (driver disabled), no `tty3.driver` (3 terminals), 11 GPIO ports, ROMFS at `0x080E0000` |

The configuration of `initsys` is checked on PC by:

    tools/initcheck.py --project hil --bsp projects/hil/bsp/stm32h747i-disc1.bsp
    tools/initcheck.py --project hil --bsp projects/hil/bsp/stm32f746g-disco.bsp

The build command is executed in a copy of the workspace, `build/hil-run/<board>/`, made from the
current files (not committed changes of the kernel and programs are tested). `config/` of the
projects and `build/` of the workspace are not changed. Each build compiles everything. Files of
the last build (`build/hil-run/<board>/build/hil/`, e.g. ELF files for the debugger) are kept until
`make clean` of the workspace. The copy keeps the kernel build directory and `config/` of this
project of the workspace untouched (builds of the user and of other boards can run at the same
time).

A test which needs a new program: add its `.mk` file (and libraries) to `appset/app/`. A board can
use own directory, set `APP_APPSET_DIR` or `APP_ROMFS_DIR` in its `build` command.

Configuration of the tests is changed in the BSP: import it, change by the configuration tool and
export (`tools/bsp_import.sh projects/hil/bsp/<board>.bsp`, `make PROJECT=hil config-app-kernel`,
`tools/bsp_export.sh projects/hil/bsp/<board>.bsp`; they work with `projects/hil/config/`).
`tools/config_sync.sh` synchronizes these BSP files too. They are independent of BSP files of
other projects, so changes of default configurations of boards have to be repeated here when the
tests should cover them.

## Running

1. Connect the ST-LINK USB (programmer and virtual COM port). Close other users of the port.
2. Check `projects/hil/<board>.ini` (serial port and number of the ST-LINK, features). Boards:
   `stm32h747i-disc1`, `stm32f746g-disco`. All have the same MAC and IP address, connect only
   one of them to the network.
3. Run:

        tools/hiltest.py projects/hil/stm32h747i-disc1.ini            # build, flash and all tests
        tools/hiltest.py projects/hil/stm32h747i-disc1.ini udstest    # selected tests
        tools/hiltest.py --no-build projects/hil/stm32h747i-disc1.ini  # flash file of the last build
        tools/hiltest.py --no-flash -v projects/hil/stm32h747i-disc1.ini

Logs: `build/hil-logs/` (removed by `make clean`). `fstest` works in the `hil` directory of the tested file system.

Each test fails when the system reports `System assert` or an SD card read/write error in `dmesg` during it (and `boot` for
assertions of the start). The log of the board is cleared by restart and is limited, the oldest
messages of a long test can be lost.

## Docker (Linux host)

The image of the workspace contains OpenOCD, the container is privileged and has `/dev` of the
host. Run the runner in the container (created before by `./run_container.py`):

    ./run_container.py tools/hiltest.py projects/hil/stm32h747i-disc1.ini

The container works with the user of the host without its groups, so the ST-LINK and the serial
port must be accessible by this user, e.g. host file `/etc/udev/rules.d/99-dnx-hil.rules`:

    SUBSYSTEM=="usb", ATTR{idVendor}=="0483", MODE="0666"
    SUBSYSTEM=="tty", ATTRS{idVendor}=="0483", MODE="0666"

Then `sudo udevadm control --reload` and reconnect the board (the rules give access to all users).

## Service manager

Boards started by `initsys` (skipped on other boards): `initsys: units` fails on a unit in state
`failed` after the boot, `initsys: reboot` restarts the board by `reboot` (executed last) and checks
that the service manager stopped services and unmounted file systems (no `not unmounted`, file
written to `/mnt` before the reboot is read after it).

## Network tests

Enabled by `ethernet_ip`: `net: ping` (fragmented packets too), `net: tcp` and `net: udp` (data
are sent to the board and back by program `nc`, ports 5000..5002). UDP datagrams have 1024 bytes
(buffer of `nc`), so UDP fragmentation is not tested. The firewall of the PC must pass UDP port
5002 from the board when the UDP test receives nothing.

`net: tcp` fails when speed is lower than `net_min_rx_kib`/`net_min_tx_kib`.

`net: ftp load` starts `ftpd` on the board (ports 5021, 5100..5107, files in `/run`), then
downloads and uploads files at the same time with ping of fragmented packets for `net_load_time`
seconds. It fails on different data, more than 2 % lost pings or "TX error" in `dmesg`. The board
is restarted after the test. Set `ftp_password` or `HIL_FTP_PASSWORD`.

`net: restart` removes interface `inet` (`netmgr` adds it again and restarts the Ethernet driver)
and repeats the TCP test. Restart of the driver after TX error is not tested.

## Stack guard

`kernel: stack guard` starts `stacktest` (`sim-env/testappset`) which overflows its stack in several
ways (main and other thread). Each program must be terminated with `APP CRASH ... STACKOVF` in `dmesg`
and the board must not restart (`__OS_STACK_GUARD_SIZE__` of the kernel, at least 128 bytes).

## USB device

Enabled by `usb_device`: `usb: serial port` creates the virtual serial port of the board (`USBD`
driver, minor 1), finds it on the PC (`/dev/ttyACM<n>` with serial number `DNX-HIL-USB`), checks speed
of the bus (`usb_speed`, 12 also limits port `hs` to full speed) and compares data sent to the board and back (`usb_size_kib`). A second USB
cable is needed, the connector of the ST-LINK is not used:

| Board | `usb_port = fs` | `usb_port = hs` |
|-------|-----------------|-----------------|
| STM32H747I-DISC1 | - | CN1 (ULPI PHY) |
| STM32F746G-DISCO | CN13 | CN12 (ULPI PHY) |

`usb: mass storage` gives disks of the board to the PC (minors 33..): disk 0 is the ROMFS image
(`/dev/romfs`, compared with `romfs.bin` of the build), disk 1 is the SD card (`/dev/sd0`, feature
`sdcard`, the first `usb_msc_kib` KiB are read and the speed is measured). Both disks are read-only.
Then disk 0 is detached and the PC must see removed medium. Number of disks in the kernel
configuration (`__USBD_MSC_LUNS__`) must be at least 2.

The user needs access to `/dev/ttyACM<n>` and to the disks `/dev/sd<x>` (group `dialout` for the
serial port, the disks only by an udev rule), e.g. `/etc/udev/rules.d/99-dnx-usbd.rules`:

    SUBSYSTEM=="tty", ATTRS{idVendor}=="1209", ATTRS{idProduct}=="0001", GROUP="plugdev", MODE="0660", TAG+="uaccess", ENV{ID_MM_DEVICE_IGNORE}="1"
    SUBSYSTEM=="block", ATTRS{idVendor}=="1209", ATTRS{idProduct}=="0001", GROUP="plugdev", MODE="0660", ENV{UDISKS_IGNORE}="1"

`ID_MM_DEVICE_IGNORE` stops ModemManager (AT commands sent to the serial port), `UDISKS_IGNORE`
stops automatic mounting of the disks. Then `sudo udevadm control --reload-rules` and reconnect the
cable. The desktop does not show disks of the board (vendor 1209, product 0001) at all when
`UDISKS_IGNORE` is set: remove this rule to use the board as an ordinary pendrive.

## USB host

`usb: host disk` (feature `usb_host`) uses a pendrive connected to the board by an OTG adapter (micro-AB,
ID pin to ground):

| Board | `usb_host_port = fs` | `usb_host_port = hs` |
|-------|----------------------|----------------------|
| STM32H747I-DISC1 | - | CN1 (LED LD7: the board supplies the pendrive, LD5: overcurrent) |
| STM32F746G-DISCO | CN13, `usb_host_config = vbus_port=3,vbus_pin=5,vbus_low=1` | CN12 |

The host and the device tests cannot use the same connector in one run (set `usb_device = no`).
`usb_host_config` are additional keys of the driver configuration.

The test initializes the `USBH` driver (minor 0 and disk 33), waits for the pendrive, reads the first
`usb_host_kib` KiB twice and compares both reads. With `usb_host_write_kib` data after the first 32 KiB is
replaced by random data, read back and restored (a break of the test destroys data of the pendrive).
The test fails when the driver had to restart the port.

    tools/hiltest.py projects/hil/stm32h747i-disc1.ini "usb: host"

Manual tests (hub, more disks, keyboard, mouse, gamepad): `romfs/app/usb.lua` creates devices of all
functions enabled in the `USBH` configuration and shows connected devices. "No such device" after the
last disk or serial port means the end of configured ones.

    lua /etc/usb.lua                    # port hs, other: lua /etc/usb.lua start port=fs
    lua /etc/usb.lua stop               # umount file systems of USB disks first

## Optional circuits (STMod+ connector, 3.3 V logic, common ground)

Pin numbers follow pin names of the BSP (`PMODn_*`); verify them with the board schematic.
Supply the circuits from 3.3 V.

DS2482-100 (`ds18b20 = yes`), AD0 and AD1 to GND:

| Signal | MCU pin | STMod+ |
|--------|---------|--------|
| SCL    | PB8     | 20     |
| SDA    | PB9     | 19     |

I2C needs pull-up resistors (e.g. 4.7 kOhm to 3.3 V). One DS18B20 with external supply on the
1-Wire line of DS2482.

MCP23S17 (`mcp23s17 = yes`), A0..A2 to GND, RESET to 3.3 V:

| Signal | MCU pin | STMod+ |
|--------|---------|--------|
| CS     | PC2     | 3      |
| SCK    | PA12    | 4      |
| SO     | PB14    | 8      |
| SI     | PB15    | 9      |

## Not tested yet

QSPI flash, UDP fragmentation.
