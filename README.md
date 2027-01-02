# dnx RTOS workspace

## Overview
The dnx RTOS workspace is a set of operating system (dnx RTOS), application sets (appset),
packages (programs and libraries), configuration and tools. The purpose of this repository is an example of basic
system configuration and as a reference project. Repository constructed in that way
allows user to create many different projects in single repository (directories
`projects/<name>`, see [Projects](#projects)). It is much easier to keep system up-to-date
and also is much easier to create multi-processor projects, because programs and libraries
(`packages/`) can be shared between particular projects.

### What is dnx RTOS
dnx RTOS is a general purpose operating system for small (mostly 32-bit)
microcontrollers. It is built on top of the FreeRTOS kernel, and the dnx layer
above it is modeled on the well-known Unix architecture: drivers are visible as
device files, file systems are mounted in a single directory tree (VFS) and
programs are started from a shell like on a PC. The program layer is mostly
compatible with the C standard, so many PC programs can be ported with little
effort. The system can be thought of as a FreeRTOS kernel distribution.
The same system can be also started on PC as a Linux program (POSIX simulator),
which is used for development and automatic tests without hardware.

The operating system itself lives in the separate
[dnx-rtos-kernel](https://github.com/devdnl/dnx-rtos-kernel) repository, which is
included here as the `kernel` git submodule. The kernel is licensed under GNU
GPL version 2: programs using it by system calls (appsets) are not covered by
the license and drivers and file systems of the drvset partition can be
proprietary (exception), see `kernel/LICENSES/LicenseRef-dnx-RTOS.txt`.
Applications and libraries of the workspace use the MIT license (see
[Licenses](#licenses)).

### Main components
A complete firmware image built in this workspace consists of up to three
independent parts. Each part is compiled separately and placed in its own flash
partition:

- **kernel** – the operating system: FreeRTOS scheduler, dnx layer, drivers,
  file systems and network stack. The same kernel sources are built twice with
  different configurations: once for the application (`app-kernel`) and once for
  the boot loader (`btl-kernel`).
- **application set (appset)** – collection of programs and libraries that run on
  top of the kernel. The appset is linked as a separate image and the kernel finds
  programs through the appset table placed at a configured flash address (or it is
  linked with the kernel to one image, see [Appset modes](#appset-modes)). Appsets
  of the example project of the workspace (`projects/example`):
  - `appset/app` – regular application set (shell, system tools, servers, etc.),
  - `appset/btl` – boot loader application set (`bootloader` program),
  - `appset/mini` – single program used by the test of the appset mode 2.
- **romfs** – read-only file system image (`app-romfs`) created from the
  `romfs/app` directory of the project at build time. It is a simple way to deliver
  configuration files, scripts, web pages or graphics from the PC to the
  microcontroller.

Optionally, drivers and file systems can be built separately from the kernel and
placed in their own flash partition (**drvset**, `make build-app-drvset`, e.g.
drivers of a hardware vendor delivered without sources), see
`tools/drvset/README.md`.

Because the parts are independent, it is possible to rebuild and flash only the
part that was changed, e.g. only the appset during application development.

### Kernel features
- Unix-like architecture: device files in `/dev`, VFS, mount points, pipes,
  standard streams, multiple program instances,
- optional users and file permissions (as in Unix systems),
- interrupts are not masked by the system (the FreeRTOS feature),
- dynamic memory allocation with simple garbage collector for programs,
- modular driver layer; drivers are initialized at runtime (`driver_init()`,
  `modprobe`),
- supported CPU families: STM32F1, STM32F3, STM32F4, STM32F7, STM32H7,
  Raspberry Pi RP2040 (Cortex-M0+), RP2350 (Cortex-M33) and PC (Linux POSIX simulator, x86),
- drivers: GPIO, UART/TTY, SPI, I2C, CAN, ADC, PWM, DMA, RTC, WDG, CRC, IRQ,
  SDMMC, SD over SPI, QSPI, ETH, ENC28J60, W5500, USB device and host, LTDC,
  DCI, external memory controller, software I2C and SPI on GPIO pins, UARTs
  MAX3107/3108/3109, 1-Wire, I2C/SPI EEPROM, NOR flash, NVM, partitions (GPT,
  MBR), encrypted volumes (LUKS1), cryptography (`/dev/crypto`), memory block,
  loop, sound, DHT11, encoder timer, zero/null, urandom, host disk (simulator)
  and others (table of drivers and architectures: `kernel/README.md`),
- file systems: ramfs, procfs, romfs, FAT/exFAT (fatfs), EXT2/3/4 (ext4fs),
  eefs (EEPROM file system), flatfs, appsetfs (programs of appsets), hostfs
  (host directory, simulator), owfs (1-Wire devices, e.g. temperature of DS18B20
  sensors),
- network: TCP/IP (inet: lwIP or hardware sockets of a network chip, e.g.
  W5500), WireGuard VPN, CAN network (cannet), simple serial protocol (sipc),
  Unix domain sockets (uds: socket files with permissions and abstract names).

The minimal hardware requirements are about 64 KiB of flash and 20 KiB of RAM,
but the real needs depend on the configuration.

### Application set
The application appset of the example project (`projects/example/appset/app`) contains a
reference set of programs, e.g.:

- shell and terminal: `dsh`, `login`, `tmux`, `more`, `ed` (line editor),
- full-screen (TUI) programs: `nano` (text editor), `hexed` (hexadecimal
  editor), `mc` (file manager), `dialog` (dialog boxes from scripts),
  `tuidemo`, games: `breakout`, `invaders`, `snake`, `tetris`,
- file tools: `ls`, `cat`, `cp`, `mv`, `rm`, `mkdir`, `touch`, `chmod`, `chown`,
  `dd`, `find`, `grep`, `head`, `tail`, `wc`, `hexdump`, `md5sum`, `sha256sum`,
  `echo`, `mkfifo`, `mknod`,
- archives and transfer of files: `tar` (also `.tar.gz`, e.g. export of a whole
  directory), `gzip`, `rb` and `sb` (YMODEM/XMODEM by terminal or serial port),
- storage: `mount`, `umount`, `df`, `sync`, `mkext` (ext2/ext3/ext4 formatter
  without library, e.g. `mkext -e 4 -j -i /dev/sd0p2`), `mkeefs`, `mkflatfs`
  (file system formatters), `fdisk` (GPT and MBR partition table editor, e.g.
  `fdisk -g -n 0::+64M -c 1:boot -n 0:: -c 2:data /dev/sd0`), `cryptsetup`
  (encrypted volumes LUKS1 of CRYPT driver, actions and options of Linux
  cryptsetup, e.g. `cryptsetup open /dev/sd0p2 data` and `mount
  /dev/mapper/data ...`; `cryptsetup benchmark` shows functions done by
  hardware; guide: `guide/crypt.md`), `storinit` (storage initialization),
  `iostat` (block device statistics), `fsbench` (file system performance of
  directory, e.g. `fsbench -D /dev/sda1 /mnt`),
- start of the system and services: `initsys` (service manager: drivers, mounts
  and services described by unit files, see
  `packages/dnx/apps/initsys/README.md`), `initctl` (its control, e.g. `initctl
  status`), `initd`, `siminit`, `crond` and `crontab` (scheduled commands),
  `syslogd`, `logger` and `logread` (system log in a file, remote server),
- system tools: `top`, `ps`, `kill`, `free`, `memmon`, `dmesg`, `irqstat`
  (interrupt statistics), `lsmod`, `modprobe`, `uptime`, `uname`, `date`, `dstd`
  (daylight saving time), `time`, `reboot`, `shutdown`, `licenses` (prints the
  licenses file of the build),
- hardware tools: `i2cdetect`, `i2cget`, `i2cset`, `spitool`, `gpioget`,
  `gpioset`, `owscan` (1-Wire devices), `flashtool` (flash memory: read, write,
  verify, erase, CRC), `memtest` (RAM, SDRAM),
- network: `ifconfig`, `netmgr`, `wg` (WireGuard: keys and status, guide:
  `guide/wireguard.md`), `ping`, `nc` (TCP/UDP client and server), `ethstat`,
  `httpsrv` (HTTP server with Lua scripting), `ftpd`, `telnetd`, `sntpd`,
  `mdnsd` (mDNS responder, name `<host>.local`), `mqtt_broker`, `mqtt_pub`,
  `mqtt_sub`, `tuyactl` (Tuya devices in the local network)
  (`telnetd`, `ftpd`, `mqtt_broker` and `login` accept accounts of the
  `passwd`/`shadow` files managed by `passwd`, see `packages/dnx/libs/auth/auth.h`;
  lines of the default files can be created on PC by `tools/mkpasswd.py`),
- CAN: `candump`, `cansend` (format of can-utils), `canstat`,
- firmware: `fwcrypt` (verifies and decrypts files encrypted and signed on PC by
  `tools/fwcrypt.py`: AES-256-CTR, Ed25519 signature of the encrypted file;
  library `packages/dnx/libs/fwcrypt` for own update programs and bootloaders;
  guide: `guide/fwcrypt.md`),
- users: `su`, `sudo`, `id`, `whoami`, `chown`, `chmod`, `passwd` (optional users and
  file permissions: kernel `__OS_ENABLE_PERMISSIONS__`, libc
  `__LIBC_PERMISSIONS_ENABLE__`),
- interpreters: `lua`, `luac`, `tcl`,
- tests: `fstest` (file systems), `cryptotest` (`/dev/crypto`: known answers,
  `-b` speed), `udstest` (Unix domain sockets), `inettest` (TCP/IP), `dmatest`
  (DMA), `i2ctest` (I2C master and slave, two connected buses), `keytest` and
  `ttyread` (terminal), `perf` (performance measurements and stress tests, e.g.
  `perf -b stdio` compares buffered and unbuffered file streams),
- USB (guide: `guide/usb.md`): `usbinput` (events of USB keyboard, mouse and
  gamepad, USBH driver), examples `usbdevmouse` and `usbdevkbd` (USB mouse and
  keyboard, HID interface of the USBD driver).

The first process started by the kernel (`__OS_INIT_PROG__` of the kernel
configuration) is responsible for initializing drivers, mounting file systems
and starting the user programs. It is:
- `initsys` – service manager, the same program for all boards: drivers needed by
  the console and the ROMFS partition are given by its arguments in
  `__OS_INIT_PROG__`, the rest is described by unit files of the ROMFS image
  (e.g. `romfs/app/init-stm32h747`). `make initcheck-app` checks this
  configuration on PC,
- `initd` – program with the start sequence written in C, specific to the appset
  (BSP `stm32f746g-disco`),
- `siminit` – the program used in the simulator.

Programs and libraries shared by appsets and projects are packages placed in
`packages/<source>/apps/<name>/` (programs) and `packages/<source>/libs/<name>/`
(libraries). The source `dnx` contains packages of dnx RTOS (updated with the
workspace), other sources are own packages of projects shared by projects of the
workspace (e.g. `packages/machine/`, with own `LICENSE.spdx`). An appset contains
a program by the file `<appset>/programs/<name>.mk`:
```make
PROG_ROOT_CAT = $(PACKAGES)/dnx/apps/
include $(PACKAGES)/dnx/apps/cat/Makefile.in
```
Programs specific to a single appset are directories in `<appset>/programs/`
with `Makefile.in` (`initd`, `siminit`, `bootloader`, `PROG_ROOT_<NAME>` is
set by the build). All programs of the appset are built except programs listed
in `__PROGRAMS_EXCLUDE_LIST__` of the appset configuration
(`config/<appset>/programs/programs_flags.h` of the project).
Stack size of programs (main thread or all threads) is changed by
`__PROGRAMS_STACK_LIST__` of the same file, see [tools/appset/README.md](tools/appset/README.md).

Packages are added to and removed from an appset by
the appset editor `tools/appset/appsetedit.lua` (TUI by the `dialog` program),
e.g. `make edit-example-app-appset` (also `edit-<project>-btl-appset`,
`edit-<project>-sim-appset`), the editor shows packages by categories, see
`tools/appset/README.md`.

The program name (command) is the name of the `.mk` file or of the program
directory and can contain `.` and `-` (e.g. `mkfs.eefs`). The program source
declares it by `PROGRAM_PARAMS(<identifier>, ...)`, where the identifier is
the name with other characters than letters, digits and `_` replaced by `_`
(`PROGRAM_PARAMS(mkfs_eefs, STACK_SIZE_1K);`).

The appset directory contains only programs and libraries. All appsets are
built by the common build base `tools/appset` (Makefile, default
configuration, scripts) with the appset directory, the configuration and the
build directory given as arguments, e.g.:
```
make -C tools/appset all APPSET_DIR=projects/example/appset/app \
     CONFIG_DIR=projects/example/config/app-appset BUILD_DIR=build/example/app-appset
```
The top-level targets (`build-app-appset`, `build-btl-appset`, ...) do this,
see `tools/appset/README.md`. Definitions of the project for programs are set by
`APPSET_DEFS` in `project.mk` of the project (e.g. `APPSET_DEFS = MYPROJECT HW_REV=2`):
the build puts them to `build/defs.h` of each appset, of the board and of the
simulator (`#include <build/defs.h>`, `#ifdef MYPROJECT`). A new appset is a new directory with
`programs/` and `libs/` (`appset/<name>` of the project) and its configuration in `config/` of
the project (copy of the default configuration `tools/appset/config`). The ROMFS image is built
the same way by `tools/romfs` from the directory with files of the image (`romfs/app`).
Files that are not needed on a board (e.g. units of other boards) are excluded by
`__ROMFS_EXCLUDE_LIST__` of the ROMFS configuration, e.g. `init-* !init-rp2040 sim`: the last
matching pattern decides, `!` adds files again, so a new directory `init-<board>` does not make
images of other boards bigger. The same configuration selects compression of files
(`__ROMFS_COMPRESSION__`), identical files stored once (`__ROMFS_DEDUPLICATION__`),
owner and permissions of files (e.g. `__ROMFS_PERMISSIONS__ "/shadow:0600"`) and the
partition size checked by the build (`__ROMFS_SIZE__`).

Programs of the main appset (`__PROJ_APPSET_TABLE_ADDRESS__`) are started by
name. More appsets can be programmed in other flash partitions (linked for
their address, executed in place) and mounted by the `appsetfs` file system
from a memory region device (`MEMBLOCK`); its programs are executable files of
the mount point:
```
modprobe -i MEMBLOCK 1 0 /dev/appset1 -c memory_address=0x08100000,block_size=524288,access=rdonly
mount /dev/appset1 appsetfs /opt/progs
ls /opt/progs
/opt/progs/heating
mount - appsetfs /bin        # programs of the main appset as files (done by initsys, initd)
```
A program is started by path, or by name when it is not found in the main
appset and the kernel finds it in a directory of the program search path
(`__OS_PROGRAM_PATH__`, e.g. `"/bin:/opt/progs"`; programs read it by
`confstr(_CS_PATH)`, `dsh` completes program names from these directories,
`/bin` is the main appset mounted by `initsys` and `initd`). Program files are
empty, read-only and executable. The appset can be unmounted when none of its
programs is running (`EBUSY` otherwise) and the same appset cannot be mounted
twice. `df` shows the partition size (memory region of the `MEMBLOCK` device,
`__PROJ_APPSET_TABLE_SIZE__` of the kernel configuration for the main appset)
and the space used by the appset image.

### Appset modes
The option *Appset mode* of the kernel configuration (`__OS_APPSET_MODE__` of
`os/os_flags.h`, `make config-<project>-app-kernel`) selects where the appset is:

| Mode | Appset | Programs |
|---|---|---|
| 0 Separate partition (default) | own image in the partition at `__PROJ_APPSET_TABLE_ADDRESS__` | all, processes, shell, appsetfs |
| 1 Linked with kernel | linked with the kernel to one image | as in mode 0 |
| 2 Single application (mini) | linked with the kernel, exactly one program | the program only |

In modes 1 and 2 the image is smaller: printf/scanf code is in the image once
(the kernel uses the formatter of libc), only syscalls used by programs are
linked (libc leaves references `__dnx_sc_<n>` of used syscalls, the kernel
dispatcher is generated by `kernel/tools/mksyscalltab.py`), the vector table has
its natural size and there is no gap before the appset partition (aligned to
flash sectors in mode 0). The gain grows with a smaller configuration, e.g. a
kernel with a few drivers and one program is 18-28 % smaller (STM32F1/F4).
Mode 2 is for small devices with one application: the kernel starts the only
program of the appset (`__OS_INIT_PROG__` is not used, `argv[0]` is the program
name), `system()`/`process_create()` of the program fail (`ENOENT`), exit of the
program (return from `main()`, `exit()`, `abort()`) or its crash restarts the
system (file systems are synchronized before), so the program runs in a loop.
Threads, file systems, drivers (e.g. `dev://UART:0:0` without TTY) and
`global` work as in mode 0.

The mode is set only in the kernel configuration, the appset configuration is
the same: the targets of the projects build the appset together with the kernel
(`build-<project>-app-kernel` builds the appset first, libc gets
`__LIBC_APPSET_LINKED__`, tools/appset creates `appset.o` and
`appset.syscalls`), `build-<project>-app-appset` only reports that the appset is
linked with the kernel, the merged hex file and the update package have no
appset partition, `install-<project>-app-appset` stops. Projects with their own
target files keep working in mode 0; for modes 1 and 2 the target files pass the
appset to `build_kernel` and the kernel configuration to `build_appset` (see
`projects/example/target_app.mk`). `APPSET_MODE=<mode>` given to make overrides
the configuration (the kernel is built with a copy of the configuration in
`build/<project>/kconfig`), e.g. tests in the simulator: `make test-example-sim
APPSET_MODE=1` (all tests with the appset linked with the kernel) and `make
test-example-sim-mini` (mode 2, program `projects/example/appset/mini/minitest`).
The kernel cannot be built alone in modes 1 and 2 (`kernel/tools/tests.sh` uses
mode 0). In modes 1 and 2 the program is linked with the kernel (licensing of
programs, see [What is dnx RTOS](#what-is-dnx-rtos)).

### Libraries
The `packages/dnx/libs` directory contains libraries shared by all appsets (and by
possible other sub projects): `libc` (dnx RTOS C library: POSIX-like API,
buffered streams — regular files are fully buffered, terminals, pipes, devices
and `stderr` unbuffered, `setvbuf()` selects other mode), `lua`, `zlib`,
`luadnx` (Lua bindings to dnx RTOS services), `fastlz`, `libmqtt`,
`http-parser`, `http-multipart-parser`, `fpkg`, `bs` (binary serialization),
`conf_parser`, `libtui` (text user interface), `llist`, `tinyexpr`, `utcl`,
`crc`, `chsum`, `md5`, `sha1`, `sha256`, `fwcrypt` (encrypted and signed
firmware files), `tuya` (local protocol of Tuya devices) and `auth` (user
authentication: `passwd`/`shadow` files with PBKDF2-SHA256 hashes, limit of
failed logins). Libraries are attached to particular appset by
makefiles placed in `<appset>/libs` (`<name>.mk`: `LIB_ROOT_<NAME> = $(PACKAGES)/<source>/libs/` and
`include $(PACKAGES)/<source>/libs/<name>/Makefile.in`), local libraries of the appset are
directories with `Makefile.in` (e.g. `projects/example/appset/app/libs/liblocal`).

### Board Support Packages
Configuration of a project for a selected board is stored in a single BSP file
(`bsp/*.bsp` of the project, keys are paths of its configuration directories
`config/<name>/...`). BSPs of the example project (`projects/example/bsp`):

- `stm32h747i-disc1.bsp` – STM32H747I-DISCO board, default configuration of the
  project (`config/app-*`), started by `initsys` (units: `romfs/app/init-stm32h747`),
- `stm32h747i-disc1_with_btl.bsp` – the same board and units with boot loader,
- `stm32f746g-disco.bsp` – STM32F746G-DISCO board,
- `rp2040.bsp` – Raspberry Pi Pico (RP2040): console on UART0 (GP0 TX, GP1 RX, 460800 bps), started by
  `initsys` (units: `romfs/app/init-rp2040`), SPI0 (`/dev/spi_sd`: GP16 MISO, GP17 CS, GP18 SCK,
  GP19 MOSI) with optional SD card (`initctl start mnt`; FAT, ext4, flatfs),
  I2C0 (GP4 SDA, GP5 SCL) and I2C1 (GP6 SDA, GP7 SCL), 100 kHz,
  watchdog driver (5 s, not started at boot), USB device: root shell on USB serial port
  (`initctl start usbcon`, on PC `/dev/ttyACM<n>`), mouse, keyboard and disks (`modprobe -i USBD`),
- `rp2350.bsp` – Raspberry Pi Pico 2 (RP2350, ARM cores): the same pins and devices as on Pico (units:
  `romfs/app/init-rp2350`), additionally hardware random number generator (URANDOM) and ADC (channels 0-2:
  GP26-GP28, 3: GP29, 1/3 of VSYS). Pins of ADC must be in mode `Analog`: an enabled digital input pulls
  the pin to about 2.2 V (errata RP2350-E9),
- `zl26arm.bsp` – KAMAMI ZL26ARM (STM32F107VC): console on USB serial port (`/dev/ttyACM0`),
  Ethernet (started by hand: `initctl start netmgr`, RAM is too small for network and shell),
  microSD over SPI; programs linked with the kernel (appset mode 1, 256 KiB flash),
- `posix-sim.bsp` – POSIX simulator (`config/sim-*`).

### Workspace structure
- `guide` – user guides of features spanning the kernel, programs and PC tools
  (encrypted volumes, encrypted firmware files, USB, WireGuard; see
  `guide/README.md`),
- `packages/dnx/apps` – programs of dnx RTOS shared between appsets and projects,
- `packages/dnx/libs` – libraries of dnx RTOS shared between appsets and projects,
- `packages/<source>` – own packages of projects (`apps/`, `libs/`),
- `kernel` – dnx RTOS kernel (git submodule),
- `projects` – projects of the workspace, one directory per project (see
  [Projects](#projects)): `example` (reference project: application, boot
  loader and POSIX simulator) and `hil` (tests on real boards, see
  `projects/hil/README.md`),
- `sim-env` – simulation environment of the POSIX simulator (board model:
  Lua description of hardware connected to the microcontroller, pages of the
  board panel, see `sim-env/README.md`),
- `tools` – workspace tools: the core of the Makefile (`tools/workspace.mk`;
  targets of partitions are in the projects, e.g. `projects/example/target_*.mk`),
  build bases of appsets (`tools/appset`) and romfs (`tools/romfs`) with their
  default configurations and of drvset (`tools/drvset`), helper scripts (BSP
  import/export, flashing, OpenOCD, terminal, linker script generator, Docker
  image, simulator tests `simtest.py`, tests on real boards `hiltest.py`, board
  panel `simpanel.py`), updated with the workspace (see `tools/README.md`),
- `utils` – scripts and tools of the user project (not changed by the
  workspace), optionally with own `AGENTS.md`,
- `build` – outputs of projects (`build/<project>/`: binaries and build
  directories of appsets and romfs `build/<project>/<configuration name>/`,
  created after compilation),
- `Makefile` – Makefile of the workspace: selects the project (`PROJECT`,
  default `example`) and includes its `project.mk`,
- `AGENTS.md` – rules of the workspace for AI coding agents, details of its
  parts are in `AGENTS.md` of `kernel`, `packages/dnx`, `sim-env` and `tools`,
  rules of the user project in `projects/<name>/AGENTS.md` and `utils/AGENTS.md`
  (template to copy: files of the workspace are read only in a project).

### Projects
Each project is a directory `projects/<name>` (paths of the project in this
document, e.g. `config/app-kernel`, are relative to it):
- `project.mk` – Makefile of the project (see below),
- `config/` – configuration of all parts of the project, one directory per
  configuration, the name ends with its type: `<name>-kernel`,
  `<name>-appset`, `<name>-romfs` (the example project: `app-kernel`,
  `app-appset`, `app-romfs`, `btl-kernel`, `btl-appset` and the POSIX
  simulator `sim-kernel`, `sim-appset`, `sim-romfs`),
- `appset/<name>/` – application sets: programs (`programs/`) and libraries
  (`libs/`), e.g. `appset/app`, `appset/btl`,
- `romfs/<name>/` – content of romfs images, e.g. `romfs/app`,
- `dist/` – files added to the application FPKG update package,
- `drvset/` – drivers and file systems of the drvset partition (optional),
- `bsp/` – board support packages of the project,
- `AGENTS.md` – rules of the project for AI coding agents (optional), a
  supplement to the main `AGENTS.md`, which belongs to the workspace and is
  overwritten by its update. Agents that load files of parent directories get
  both files when started in the directory of the project.

The project is selected by `PROJECT` of make (`make PROJECT=hil build-app`,
also from the environment, as for `tools/simtest.py` and `tools/initcheck.py`)
or by its name in the target: `<verb>-<project>[-<rest>]` runs the target of
the project with this name when the project defines it (`make
build-dryer-hmi-app`: target `build-dryer-hmi-app` of the project `dryer`),
otherwise the target `<verb>[-<rest>]` of the project (`make build-hil-app`,
`make build-example-app-appset`, `make config-example-sim-kernel`); targets without the name of a project
given with targets of one project belong to this project (`make clean
build-dryer`); targets of several projects are built one after another, the longest matching name of a
project is used, so names of projects shall differ from target words like
`app` or `sim`. `make help` shows targets of all projects, `make
help-<project>` targets of one project. Completion of targets (bash, zsh)
offers targets of all projects with their names: they are listed in
`build/make-targets.mk` (included by the Makefile of the workspace, created
again when makefiles of the projects are changed and by `make clean`). Outputs are placed in `build/<project>/`. A project is created by a copy of
`projects/example` (only the directories it needs). Several boards or
processors with the same code use more configurations with own names (e.g.
`f7-app-kernel` and `h7-app-kernel` for one `appset/app`), each processor with
own code is a separate project (`projects/controller`,
`projects/thermometer`). Builds of projects use the same kernel build
directory (`kernel/build`), so they are built one after another.

A product made of several processors (e.g. a machine with HMI, NC, WLM and PM)
is a project of each processor and a project of the product, which only puts
them together: its targets build the projects of the processors by the macro
`project_make` and make the package of the product from their outputs. The
projects of the processors do not depend on the product (a processor can be
used by another product); definitions given by the product are passed by
`PRODUCT_DEFS` (added to `APPSET_DEFS` of the project), code shared by the
processors (e.g. their protocol) is a library of own packages, e.g. `packages/machine/libs`:
```make
# projects/machine/project.mk
include tools/workspace.mk

build-machine : _build_prepare
	@$(call project_make, hmi, build-hmi-app)
	@$(call project_make, wlm, build-wlm-app, PRODUCT_DEFS="MACHINE_X HW_REV=2")
	@$(COPY) build/hmi/hmi-app.hex build/wlm/wlm-app.hex $(TARGET_DIR_NAME)
```
The macro runs make of the project (`projects/<name>`) with its settings and
outputs (`build/<name>/`), variables of the command line of make are passed to
it.

### Makefile of the project
The `project.mk` of the project contains settings of the project and includes
the core of the workspace `tools/workspace.mk`, which is updated with the
workspace (the top-level `Makefile` of the workspace includes `project.mk` of
the selected project, `PROJECT_DIR` is its directory): macros (`build_kernel`,
`build_appset`, `build_sim_kernel`, `build_sim_appset`, `build_romfs`,
`build_drvset`, `check_drvset`, `merge_hex`, `dist_files`, `dist_pack`,
`licenses_report`, `install_hex`, `config_*`, `edit_appset`, ...), `help`,
`clean`, `workspace-sync`, `test-drvset`. Targets of the partitions belong to
the project, they are defined by the macros of the core. The reference project
`example` has them in files included by its `project.mk`:
- `projects/example/target_app.mk` – application (`app-kernel`, `app-appset`,
  `app-romfs`, update package from `dist`, drvset partition):
  `build-app*`, `clean-app-appset`, `install-app*`, `config-app-*`, `edit-app-appset`,
  `initcheck-app`, `appset-rungens`; directories
  `APP_APPSET_DIR`, `APP_ROMFS_DIR`, `APP_DIST_DIR`, `DRVSET_DIR`, configuration names
  `APP_KERNEL_CONFIG`, `APP_APPSET_CONFIG`, `APP_ROMFS_CONFIG`,
- `projects/example/target_btl.mk` – boot loader (`btl-kernel`, `btl-appset`):
  `build-btl*`, `install-btl`, `config-btl-*`; directory `BTL_APPSET_DIR`, configuration
  names `BTL_KERNEL_CONFIG`, `BTL_APPSET_CONFIG`;
  with targets of the application (included before) also `build-all` and
  `install`,
- `projects/example/target_sim.mk` – POSIX simulator (`sim-kernel`, `sim-appset`,
  `sim-romfs`, other appsets `SIM_APPSETS`, drvset partition
  `SIM_DRVSET_DIR`): `build-sim*`, `run-sim`, `run-sim-example`, `attach-sim`,
  `config-sim-*`, `edit-sim-appset`; directories `SIM_APPSET_DIR`, `SIM_ROMFS_DIR`,
- `projects/example/target_test_sim.mk` – tests in the simulator: `test-sim`,
  `test-sim-mini`, `test-sim-inethw` (needs `target_sim.mk`).

A new project copies the files of `projects/example` it needs (e.g.
`project.mk` and `target_app.mk`, the project `hil` has its own copy of
`target_app.mk`) and edits them freely: the workspace does not change files of
projects, so updating the workspace does not need merging of the Makefile of
the project. The logic shared by projects (building of partitions, merging of
hex files, update packages, drvset, licenses) is in the macros of the core, so
fixes reach all projects with the update of the workspace; the targets only
call the macros. A project with another layout (e.g. a framework without
bootloader) defines own targets by the macros of the core in `project.mk`
(the files of `example` show how to do it). Minimal project with own layout
(`projects/myproject/project.mk`, configurations `config/my-kernel`,
`config/my-appset`, `config/my-romfs`; `make PROJECT=myproject build-my`):
```make
include tools/workspace.mk

help ::
	@$(ECHO) "Project targets:"
	@$(ECHO) "   build-my            build kernel, appset and romfs"

build-my : _build_prepare
	@$(call build_romfs, $(PROJECT_DIR)/romfs/my, my-romfs)
	@$(call clean_kernel)
	@$(call build_kernel, my-kernel)
	@$(call build_appset, $(PROJECT_DIR)/appset/my, my-appset, myboard, myopts)

initcheck-my :
	@$(call initcheck, my-kernel, $(PROJECT_DIR)/appset/my, $(PROJECT_DIR)/romfs/my)
```
Settings of the core and of the targets of `example` are defined by `?=` and set
before `include` (names of simulator configurations `SIM_KERNEL_CONFIG`,
`SIM_APPSET_CONFIG`, `SIM_ROMFS_CONFIG`, options of `run-sim-example`
`SIM_EXAMPLE_OPTS`, programs, ...), help of the project is added by `help ::` rules, additional cleaning by
`clean ::` rules (`clean` of the core cleans the kernel and removes `build/`:
outputs of all projects, copies of HIL tests `build/hil-run/` and their logs
`build/hil-logs/`). Configurations are `$(CONFIG_ROOT)/<config>` (default
`$(PROJECT_DIR)/config`), outputs are in `$(TARGET_DIR_NAME)` (default
`build/$(PROJECT)`). Macros (details in comments of `tools/workspace.mk`):
`build_kernel <config>`, `build_appset <appset directory> <config> <board name>
<project options>`, `build_sim_kernel <config>`, `build_sim_appset <appset
directory> <config directory> <build name> <program table symbol>` (more
arguments of these four macros are needed only by [appset modes](#appset-modes)
1 and 2), `build_romfs <directory> <config>`, `project_make <project> <targets>
<variables>`, `initcheck <kernel config> <appset directory> <romfs directory>`
(check of the start configuration of initsys by `tools/initcheck.py`),
`build_drvset <drvset directory> <kernel config> <drvset config> <build name>`,
`check_drvset <drvset directory> <kernel config> <drvset config> <build name>
<kernel ELF>`, `merge_hex <output hex> <input hex files>`, `dist_files <package
name> <directory of files> <file>:<name in package> ...` and `dist_pack <package
name>` (update package `$(PROJECT)-<name>.fpkg` from
`$(TARGET_DIR_NAME)/<name>-dist`), `licenses_report <output name> <title> <files
lists> <appset directories>`, `clean_kernel`, `clean_appset <config>`,
`clean_romfs <config>`, `install_hex <file in build directory>`,
`config_kernel|config_appset|config_romfs|config_drvset <config>`,
`edit_appset <appset directory>`.

## Getting started

### Clone repository
The kernel is a git submodule, so the repository should be cloned with
submodules:
```
git clone --recurse-submodules https://github.com/devdnl/dnx-rtos-workspace.git
```
or in already cloned repository:
```
git submodule update --init
```

### Build environment
The recommended way is to use the prepared Docker image that contains all needed
tools (GNU Arm Embedded toolchain 10.3-2021.10, i686 musl toolchain for the
simulator, OpenOCD, srecord, Python, Lua, dialog, minicom, dosfstools, e2fsprogs,
cryptsetup, gdb, clang-format, StyLua, etc.):
```
cd tools
./build_docker_image.py
cd ..
./run_container.py              # interactive shell in the container
./run_container.py make build-app   # run single command in the container
```
The container is created once per workspace directory and the workspace is
mounted at the same path as on the host. A single command stops the container
after it is done, unless the container is already running (interactive shell in
another terminal), then the command is only run in it. After the image is rebuilt (e.g.
`tools/Dockerfile` was changed) the old container has to be removed
(`docker rm <name>`), then it is created again from the new image. On Linux the
container is started in privileged mode with the host network and `/dev`, so
the host serial ports and TAP interfaces are available also in the container.
Directories of the workspace synchronization outside the project
(`utils/workspace_sync.toml`: `[workspace] path`, `[kernel] path`) are mounted
too, at the paths seen by `tools/workspace_sync.py` (a link to the workspace
next to the project works in the container); a container created before has to
be removed to get them (`run_container.py` prints a warning).

On Windows and macOS the container has no host network, so ports have to be
published when the container is created. The default ports of the workspace are
always published: 2345 (gdbserver) and 8080 (board panel of the simulator).
Other ports of a project (e.g. a panel of its second simulator) are listed in
`utils/run_container.toml` of the project (example `tools/run_container.toml`)
or given by options before the command:
```
./run_container.py -p 8081 -p 8090:8080   # port 8081, panel at port 8090 of the host
./run_container.py -p 8081-8090           # range of ports 8081..8090
```
`run_container.py` prints a warning when an existing container does not publish
them (it has to be removed and created again). On Linux ports are ignored.

### Select board
Import the BSP file of the selected board to the `config` directory of its
project (BSP file `projects/<name>/bsp/<board>.bsp` is imported to
`projects/<name>/config`; a BSP file in other location needs the project
directory in the environment variable `PROJECT_DIR`):
```
./tools/bsp_import.sh projects/example/bsp/stm32f746g-disco.bsp
```
Configuration directories included in the BSP file (e.g. `config/app-*` and
`config/btl-*` of a board) are reset to the default configuration before
import, so the result does not depend on the previous configuration; other
directories are not changed (`--no-reset` applies the BSP values on the current
configuration). The simulator configuration (`config/sim-*`) is stored in
`bsp/posix-sim.bsp`.

The current configuration of a project can be saved as a BSP by `./tools/bsp_export.sh`:
```
./tools/bsp_export.sh projects/example/bsp/my-board.bsp               # all directories (default, same as "all")
./tools/bsp_export.sh projects/example/bsp/my-board.bsp "app*|btl*"   # only application and bootloader
PROJECT_DIR=projects/example ./tools/bsp_export.sh ~/my-sim.bsp sim-  # only simulator, file outside the project
```
Directories are given as patterns separated by `|` (pattern with `*` is a shell
pattern, other patterns are prefixes, e.g. `app-|sim-`); patterns with `*` or
`|` must be quoted in the shell. Relative paths of BSP files are relative to the
current directory. Each directory is
optimized for its CPU architecture (`__CPU_ARCH__`): files of other
architectures are not exported, they have default values after import.

`./tools/config_sync.sh` synchronizes configuration directories and BSP files
of all projects with the default configurations (after a new configuration
flag is added to the kernel, appset or romfs): new flags are added to
`projects/*/config` with default values (values of the projects are kept), BSP
files `projects/*/bsp/*.bsp` are imported to a temporary directory and exported
again with the same directories, then BSP files given as arguments are applied
in the given order (`./tools/config_sync.sh projects/example/bsp/stm32h747i-disc1.bsp
projects/example/bsp/posix-sim.bsp`).

### Update of the project from the workspace
A project based on the workspace is updated by `make workspace-sync`
(`tools/workspace_sync.py`, Python 3.11+) according to the definition file of
the project `utils/workspace_sync.toml` (example with description of all
options: `tools/workspace_sync.toml`):
- workspace: local directory (`path`) or git repository (`git`, `ref`),
- kernel: checked out from git as detached HEAD (`ref`: branch, tag, commit or
  `"workspace"` – commit used by the workspace) or copied from a directory,
- `[[sync]]` entries: directories and files of the workspace copied to the
  project (`mode = "mirror"` also removes files not existing in the workspace,
  `"update"` keeps other files), with `include`/`exclude` patterns (own files
  of the project in directories of the workspace) and another destination
  (`dst`, e.g. a workspace appset as a base of an appset of the project),
- configuration: `tools/config_sync.sh` with BSP files of the project that
  restore its configuration (optional).

Copy also `utils/AGENTS.md` of the workspace to the project: it tells AI agents
that they work in a project and must not change files of the workspace.

Destinations and the kernel that are symbolic links in the project (shared
directories) are skipped; relative paths of the definition resolve symbolic
links.

Options (`SYNC_OPTS="..."` of make): `-n` shows changes without changing
anything, `-v` lists changed files, `-s files,kernel,config` selects steps,
`-c FILE` another definition file, `-f` synchronizes even with uncommitted
changes in synchronized paths (refused by default).

### Configuration
Each part has its own configuration (TUI configtool, `PROJECT=<name>` selects
other project):
```
make config-app-kernel
make config-app-appset
make config-app-romfs
make config-btl-kernel
make config-btl-appset
make config-sim-kernel      # simulator, also config-sim-appset, config-sim-romfs
```
Programs and libraries of appsets are selected by `make edit-app-appset`,
`edit-btl-appset` and `edit-sim-appset` (see [Application set](#application-set)).

A configuration can include own definitions of the project: optional file
`project_config.h` in the configuration directory (`config/<name>/`) is
included by `config.h` of the configuration, both by the C preprocessor and by
Make. The configuration tools, BSP import and `tools/config_sync.sh` do not
change it, so it is the place for definitions shared by several
configurations of the project, e.g. `config/dryer-hmi-app-appset/project_config.h`:
```
#include "../dryer/config.h"
#/*
include $(CONFIG_DIR)/../dryer/config.h
#*/
```
(`#/* ... #*/` is the Make part of a hybrid file, lines of the C preprocessor
are comments of Make.)

### Build
```
make build-app      # application: kernel + appset + romfs
make build-btl      # boot loader: kernel + appset
make build-all      # boot loader and application in single hex file
```
Parts can be also built separately: `build-app-kernel`, `build-app-appset`,
`build-app-romfs`, `build-btl-kernel`, `build-btl-appset`. Type `make help` to
see all targets.

Results are placed in the `build/<project>` directory (`build/example`):
- `*.hex`, `*.bin`, `*.elf` files of particular parts,
- `example_app.hex`, `example_btl.hex`, `example_btl_app.hex` – merged images,
- `example-app.fpkg`, `example-btl.fpkg` – FPKG packages that can be used by
  the boot loader to update the firmware,
- `example_app.spdx`, `example_btl.spdx` (SBOM, SPDX 2.3) and
  `example_app-licenses.txt.gz`, `example_btl-licenses.txt.gz` – licenses of
  the build (see [Licenses](#licenses)).

### Licenses
Licenses of a build are created from the sources of linked objects of the
kernel and appset (`kernel/tools/licenses.py`, dependency files of objects):
each source belongs to the component described by the nearest `LICENSE.spdx`
file (directory of the file or parent directories). The list contains only
components that are really built (e.g. lwIP only with network, lwext4 only
with ext4fs):
- `<name>.spdx` – SBOM (SPDX 2.3 tag-value): components, versions, licenses
  and copyright notices, the kernel with version and commit,
- `<name>-licenses.txt.gz` – components with copyright notices and texts of
  used licenses (texts are in `LICENSES/<id>.txt` of the workspace and kernel).

`LICENSE.spdx` contains packages separated by an empty line (SPDX fields):
```
PackageName: lwIP
PackageVersion: 2.2.0
PackageDownloadLocation: https://savannah.nongnu.org/projects/lwip/
PackageLicenseDeclared: BSD-3-Clause
PackageCopyrightText: Copyright (c) 2001-2004 Swedish Institute of Computer Science.
FilesMatch: src/*.c !src/test.c        # optional: files of the package only
```
Directories of the workspace are covered by `LICENSE.spdx` of the workspace,
projects added to the workspace (programs, libraries, appsets) need own
`LICENSE.spdx` (e.g. `PackageLicenseDeclared: LicenseRef-Proprietary` and
`LICENSES/LicenseRef-Proprietary.txt`), otherwise the build prints warnings
with directories of files without license information.

The licenses file can be delivered with the device by the project, e.g. copied
to the romfs directory (`romfs/app/licenses.txt.gz`, `/etc/licenses.txt.gz` in
the system), and printed by program `licenses` (`licenses [file] | more`).

### Flash
Start OpenOCD (target is selected according to the kernel configuration
`config/app-kernel` of the project `PROJECT`, other configuration as argument)
and then install selected image. ST-LINK is used for STM32 microcontrollers, a
CMSIS-DAP probe (e.g. Raspberry Pi Debug Probe) for RP2040 and RP2350:
```
./tools/runocd.sh       # in separate terminal
make install-app        # or: install, install-btl, install-app-kernel,
                        #     install-app-appset, install-app-romfs
```
The system terminal can be opened by `./tools/terminal.sh [/dev/ttyUSBx]`
(minicom or screen, 460800 bps).

### POSIX simulator (Linux)
dnx RTOS can be started on PC as a Linux program (FreeRTOS POSIX port, 32-bit
x86 executable). The simulator uses its own configuration: `config/sim-kernel`,
`config/sim-appset`, `config/sim-romfs` of the project (appset `appset/app` and ROMFS content
`romfs/app` are shared with the application). The init program of the simulator is `siminit`.
```
make build-sim      # creates build/example/dnx-sim and build/example/sim-romfs.bin
make run-sim        # builds and starts simulator in the current terminal
```
The quickest start is the example simulation (board `sim-env/boards/example.lua`
with LEDs, buttons, sensors, displays and network devices):
```
tools/create_tap.sh       # once: TAP interface tap0 (192.168.77.1/24), sudo
make run-sim-example      # simulator, board panel at http://localhost:8080
```
`run-sim-example` starts the board panel, connects the network to `tap0`
(without the interface the simulator runs, the network is not visible from the
host) and makes `sim-env` available in `/host` (demos, e.g.
`lua /host/demos/tftdemo.lua` and `lua /host/demos/evedemo.lua`). Other
options can be added by `SIM_OPTS`, the port of the panel by `SIM_PANEL_PORT`.
Other appsets can be linked with the simulator too (e.g. the bootloader appset
or an appset of another project): `SIM_APPSETS` is a list of `<appset
directory>[:<configuration directory>]` (relative to the workspace or absolute,
default configuration `config/sim-appset` of the project), each appset is built in
`build/<project>/sim-<appset directory name>`:
```
make build-sim SIM_APPSETS="projects/example/appset/btl /home/user/project/appset"
make run-sim SIM_APPSETS=projects/example/appset/btl
```
`siminit` mounts each of them by `appsetfs` in `/opt/<appset directory name>`
(memory region device `/dev/appset<n>` of its program table, as an appset
partition of the microcontroller) and the main appset in `/bin`; programs are
started by path or found in the program search path (`__OS_PROGRAM_PATH__` of
`config/sim-kernel`, `"/bin:/opt/testappset"`). All symbols of an appset except its
program table are local, so appsets can contain the same libraries (libc) and
program names in the source code; the table of the appset is
`_program_table_desc_<appset directory name>` (debugger). `make test-sim`
always links the test appset `sim-env/testappset` (program `appsettest`: libc,
threads and child process in other appset, search order of programs, start by
path and program search path, files of `appsetfs`; mount and unmount from the
shell; program `stdiotest`: libc streams).
The simulator is built by the `i686-unknown-linux-musl-` toolchain (installed
in the Docker image on x86_64 hosts) as a static executable, so it can be
started also outside the container. Program options:
```
build/example/dnx-sim [--ram <KiB>] [--disk <n>=<file>[:ro]] [--hostfs <name>=<dir>]
              [--uart <n>=pty[:<link>]|<device>|board|stdio] [--tap <name>]
              [--usbip [<ip>:]<port>] [--usbip-attach [<ip>:]<port>[/<busid>]]
              [--board <script> [--panel <socket>]] [--drvset <file>] [--uptime <ms>]
make run-sim SIM_OPTS="--hostfs host=."
```
- `--ram` sets size of RAM (in KiB),
- `--disk` connects host file to the `HOSTDISK` driver (major number `<n>`);
  disk 0 is ROMFS image mounted by `siminit` in `/etc`
  (`--disk 0=build/example/sim-romfs.bin:ro`, used by `make run-sim`),
  disks 1..3 are initialized by `siminit` (raw device `/dev/hostdiskN`) as
  `/dev/sda`..`/dev/sdc` (`PART` disk), GPT or MBR partitions as
  `/dev/sdX1`.., named GPT partitions as `/dev/sdX-<name>`, FAT and ext4
  file systems are mounted in `/mnt/sdXn` (disk without
  partition table: `/mnt/sdX1`), e.g. `--disk 1=sd.img`; other file systems can be mounted
  manually, e.g. `mount /dev/sdb1 flatfs /mnt/flatfs`; disks 4..9 are not
  initialized by `siminit` (a disk can be also the card of the `SDMMC` driver: key
  `host_disk`), the driver can emulate hardware constraints of
  block devices, e.g. `modprobe -i HOSTDISK 4 0 /dev/blk -c
  block_size=512,buffer_align=32` (the kernel block layer splits unaligned
  requests and uses bounce buffers),
- `--hostfs` shares host directory as `<name>` (option can be used many times),
  the `hostfs` file system mounts directory selected by source
  `host://<name>[/subdir]`, e.g. `mount host://www hostfs /mnt/www`,
  `mount host://www/sub/dir hostfs /mnt ro`; `siminit` mounts directory `host`
  in `/host`,
- `--uart` connects `UART<n>` (`/dev/ttyS<n>`, n = 0..15) to the new pseudo
  terminal (its path is printed at start, optional `<link>` is a symbolic link
  to it, e.g. `--uart 1=pty:/tmp/ttyDNX1`, then `picocom /tmp/ttyDNX1`) or to
  the host serial port (e.g. `--uart 2=/dev/ttyUSB0`, baud rate, parity and
  stop bits are configured by UART `ioctl()`); not connected UART drops
  transmitted data (also when PTY is not opened by any program); the
  simulator terminal is connected to `UART0` (`/dev/ttyS0`) by default,
  `--uart 0=pty` moves the system console to PTY, `--uart <n>=stdio` connects
  the simulator terminal to other UART, `--uart <n>=board` connects the UART to
  the board model (UARTs not selected by this option can be used by the model
  too),
- `--usbip` makes the USB device of the system (`USBD` driver) available by the
  USB/IP protocol (TCP, default address 127.0.0.1). Linux connects it as an
  ordinary USB device, e.g. for simulator option `--usbip 3240`:

  ```sh
  modprobe -i USBD 0 0 /dev/usbd -c port=hs,cdc=1        # in the simulator
  modprobe -i USBD 0 1 /dev/ttyACM0
  sudo modprobe vhci-hcd                                 # on the host (package usbip)
  sudo usbip attach -r 127.0.0.1 -b 1-1                  # creates /dev/ttyACM<n>
  ```

- `--usbip-attach` connects a USB device to the USB host of the system (`USBH`
  driver), the device is exported by a USB/IP server, e.g. a real pendrive of
  Linux (bus ID from `usbip list -l`):

  ```sh
  sudo modprobe usbip-host && sudo usbipd -D            # on the host (package usbip)
  sudo usbip bind -b 1-2                                # pendrive is not available for Linux
  # simulator option: --usbip-attach 3240/1-2
  modprobe -i USBH 0 0 /dev/usbh -c port=hs             # in the simulator
  modprobe -i USBH 0 33 /dev/usbdisk0
  modprobe -i PART 0 0 /dev/usb -c path=/dev/usbdisk0,nodes=/dev/usb
  mount /dev/usb1 fatfs /mnt
  ```

- `--tap` connects the `ETH` driver (`/dev/eth`) to the host TAP interface,
  `siminit` starts `netmgr` with `/etc/sim/netmgr.conf` (static address
  192.168.77.2/24, gateway 192.168.77.1, file `romfs/app/sim/netmgr.conf`;
  additional networks are defined by sections `[interface:<name>]` and
  `[IP:<name>]`, e.g. `inet1` on W5500 of the test board),
- `--board` loads the board model – Lua script which describes hardware
  connected to the microcontroller (e.g. LEDs, buttons, connections between
  GPIO pins, I2C devices: EEPROM, I/O expander, temperature sensor, SPI
  devices: EEPROM, SD card, shift register), e.g.
  `--board sim-env/boards/example.lua`; API and device models are described
  in `sim-env/README.md`. I2C devices are created in dnx RTOS e.g. by
  `modprobe -i I2C 0 0 /dev/i2c-ee -c address=0x50,sub_addr_mode=2`,
- `--panel` creates socket of the board panel – visualization of the board
  (LEDs, buttons, values of models, LCD of the `LTDC` driver with touch panel)
  in a web browser by `tools/simpanel.py`,
  e.g. `make run-sim PANEL=1 SIM_OPTS="--board sim-env/boards/example.lua"`
  and `http://localhost:8080`; pages are defined in `sim-env/panel/` and
  `projects/<name>/sim-env/panel/` (see `sim-env/README.md`),
- `--drvset` connects the image of the drvset partition (`make build-sim-drvset`,
  `build/example/sim-drvset.bin`), its drivers and file systems are registered at
  start, see `tools/drvset/README.md`,
- `--uptime` sets the initial system time (uptime) in milliseconds, e.g.
  `--uptime 4294900000` starts about 1 minute before 32-bit millisecond
  counters wrap (2^32 ms = 49.7 days: lwIP time, timeouts of programs stored in
  32 bits); the tick counter of FreeRTOS is not changed (it handles its own wrap).

RTC (`/dev/rtc`) uses the host clock, time set in dnx is kept as offset to the
host time (until simulator restart). `Ctrl+\` terminates the simulator also
when it does not respond (e.g. a task blocked in a call of the host library),
the message shows the process running at that moment and its blocked host call,
e.g. `*** dnx RTOS simulator terminated (process "cat", blocked in host call
_host_fs_open) ***`; `reboot` restarts the simulator with the same options.

#### Disk images
Disk image with FAT and ext4 partitions can be created e.g. by:
```
truncate -s 64M sd.img
printf 'label: dos\n2048,32M,6\n,,83\n' | sfdisk sd.img
sudo losetup -P -f --show sd.img      # e.g. /dev/loop0
sudo mkfs.vfat /dev/loop0p1 && sudo mkfs.ext4 /dev/loop0p2
sudo losetup -d /dev/loop0
build/example/dnx-sim --disk 0=build/example/sim-romfs.bin:ro --disk 1=sd.img
```
Images of flatfs and eefs are formatted in the simulator by `mkflatfs` and
`mkeefs` programs (e.g. on empty image connected by `--disk 2=raw.img`).

#### Network
TAP interface is created once (the simulator does not need root privileges,
the commands are in `tools/create_tap.sh`):
```
sudo ip tuntap add tap0 mode tap user $USER
sudo ip addr add 192.168.77.1/24 dev tap0
sudo ip link set tap0 up
make run-sim SIM_OPTS="--tap tap0"
ping 192.168.77.2                     # e.g. also telnet, ftp, http servers
```
Internet access of the simulator requires NAT on the host (DNS servers are
listed in `/etc/dns.conf`), e.g.:
```
sudo sysctl -w net.ipv4.ip_forward=1
sudo iptables -t nat -A POSTROUTING -s 192.168.77.0/24 ! -o tap0 -j MASQUERADE
```

#### TCP/IP on hardware sockets
On small microcontrollers the TCP/IP stack of a network chip can be used instead
of lwIP: option *TCP/IP: hardware sockets* of the kernel configuration
(`__ENABLE_TCPIP_HW_SOCKETS__`). Programs, `netmgr.conf` and network family
`inet` are the same, lwIP is not compiled. The W5500 driver works then in the
socket mode; data wait in memory of the chip, not in RAM. `sockets=` and
`backlog=` (listening sockets) are keys of its configuration string, `irq_port=`
and `irq_pin=` select the interrupt pin (otherwise the chip is polled).

Differences from lwIP: 8 sockets (one is reserved for DHCP and DNS when DHCP is
used; more: error `EUSERS`), no loopback (127.0.0.1), datagram up to 1472 bytes,
no `TCP_KEEPINTVL` and `TCP_KEEPCNT`, a socket uses only the interface of its
network, one multicast group of a socket (`mdnsd` works and uses one socket),
raw sockets do not know TTL of received packets (`ping` prints `ttl=0`).

In the simulator this stack can use sockets of the host (driver `HOSTNET`), so
neither the chip nor TAP interface is needed:
```
make run-sim KERNEL_FLAGS="__ENABLE_TCPIP_HW_SOCKETS__=_YES_ __ENABLE_HOSTNET__=_YES_ __ENABLE_WIREGUARD__=_NO_"
```
(WireGuard of the simulator configuration needs lwIP, so it is disabled.)
Ports of the system are available on 127.0.0.1 of the host increased by 10000
(e.g. telnet 10023). `KERNEL_FLAGS` changes flags only for this build. Tests:
`make test-sim-inethw`.

#### Debugging
`build/example/dnx-sim` is one executable (kernel and programs, `-ggdb3 -Os`) debugged by
gdb (`gdb`, `gdbserver` are also in the container). The simulator runs in its
terminal as usual and the debugger is attached to it (a program started by
gdbserver is not in the foreground of the terminal and stops on the terminal
configuration):
```
make run-sim                 # terminal 1 (or run-sim-example, run target of project)
./run_container.py make attach-sim    # terminal 2: gdbserver at localhost:2345
```
`attach-sim` attaches gdbserver (`SIM_GDB_PORT`, default 2345) to the newest
running `build/example/dnx-sim`; `run_container.py` only runs the command in an
already running container. Eclipse: import `tools/dnx-sim.launch` (GDB
Hardware Debugging, `gdb`, remote target `localhost:2345`, symbols of
`build/example/dnx-sim`; set the project in the Main tab when it has another name) and
start it; the container uses the host network, so the debugger of the host
connects too. The simulator uses signals, gdb has to pass them without stopping
(initialization commands of the launch file):
```
handle SIGALRM nostop noprint pass      # tick of FreeRTOS
handle SIGUSR1 nostop noprint pass      # task switch
handle SIG33 nostop noprint pass        # musl threads
handle SIG34 nostop noprint pass
handle SIGQUIT nostop noprint pass      # Ctrl+\ terminates simulator
set print thread-events off
```
Tasks are threads of the simulator (LWP, without task names); a stop in the
debugger stops the whole simulator including the tick. `Ctrl+\` terminates the
simulator, gdbserver and the debug session.

On Windows and macOS the container has no host network: `run_container.py`
publishes the gdbserver port 2345 when the container is created (other
`SIM_GDB_PORT`: see [Build environment](#build-environment)). The gdb of the host started by Eclipse has to
support the target i386-linux (e.g. `gdb-multiarch`; gdb of MinGW usually
supports only Windows programs), or gdb of the container is used in its shell
(`gdb build/example/dnx-sim`, `target remote :2345`). When the source paths of the
container differ from the host paths (Windows), they are mapped in Eclipse
(Source Lookup, Path Mapping) or by an initialization command
`set substitute-path <container path> <host path>`.

### Automatic tests
The system can be tested without hardware (e.g. in CI) by `make test-sim`
(script `tools/simtest.py`). The simulator is started in a pseudo terminal, the
test programs are executed in the shell and their `SUMMARY:` lines are checked:

| Test             | Description |
|------------------|-------------|
| boot             | system starts, shell responds |
| `licenses: file and SBOM` | program `licenses` prints the licenses file of the build (`build/example/sim-licenses.txt.gz` in `/host`: components, license texts), `build/example/sim.spdx` has all fields of packages and texts of `LicenseRef-*` licenses |
| `devcfg: config strings` | driver configuration strings (`sim-env/tests/devcfg.lua`, `modprobe -c`): PART, FBRIDGE, UART, MEMBLOCK, invalid values |
| `devcfg: uart termios` | UART:1 configured in dnx (baud rate, stop bits) is checked on the host pseudo terminal |
| `kernel: CPU load` | CPU load of idle system, of one process and of processes shorter than 1 second, averages (`sim-env/tests/cpuload.lua`) |
| `board: gpio`    | GPIO test (`sim-env/tests/gpio.lua`) with board model `sim-env/boards/test.lua` |
| `board: i2c`     | I2C test (`sim-env/tests/i2c.lua`): EEPROM, PCF8574, LM75 models, not connected device |
| `board: softi2c` | SOFTI2C driver (I2C master on GPIO pins), levels of pins decoded by the board (`sim-env/tests/softi2c.lua`): 7-bit and 10-bit addresses, repeated START, NACK, EEPROM, I2CEE on SOFTI2C, `i2cdetect`, clock stretching and its timeout, recovery of bus, frequency |
| `board: softspi` | SOFTSPI driver (SPI master on GPIO pins), levels of pins decoded by the board (`sim-env/tests/softspi.lua`): modes 0..3, bit order, CS active high, full duplex, bus without MISO, SPIEE and SDSPI on SOFTSPI, frequency |
| `board: i2cee`   | I2CEE driver and eefs on 24C256 model (`sim-env/tests/i2cee.lua`) |
| `board: ds2482` | DS2482-100 and DS18B20 models on I2C:0, 1-Wire protocol implemented by the test (`sim-env/tests/ds2482.lua`): SEARCH ROM and ALARM SEARCH, conversion, parasite power with strong pull-up, hot-plug, CRC errors, shorted line |
| `board: pn532` | PN532 NFC controller model on I2C:0 with simulated cards (`sim-env/tests/pn532.lua`): frames, commands, MIFARE Classic (authentication, read, write, value blocks, access bits) and Ultralight, card removal, faults |
| `board: spi`     | SPI test (`sim-env/tests/spi.lua`): CS selection, bit order, mode, 74HC595 |
| `board: spiee`   | SPIEE driver and eefs on 25LC256 model (`sim-env/tests/spiee.lua`) |
| `board: mcp23s17` | two MCP23S17 models with one CS on SPI:2 (`sim-env/tests/mcp23s17.lua`, `dnx.spi`): hardware addresses, inputs and outputs, pull-ups, sequential and byte mode, interrupts, RESET pin |
| `board: uart`    | UARTs connected to board models (`sim-env/tests/uart.lua`): echo, transmission time, frame format, NMEA GPS model (sentences, PMTK commands, change of baud rate) |
| `board: max310x` | MAX310X driver on MAX3107/3108/3109 models (SPI, I2C, two UARTs of MAX3109): loopback, buffers of driver, serial lines to UARTs, baud rates, flow control, invalid configuration, chip detection, IRQ pins, release (`sim-env/tests/max310x.lua`) |
| `board: dac5571` | DAC5571 models on I2C:2 (`sim-env/tests/dac5571.lua`): output voltage, read back, fast update by more pairs of bytes, single byte ignored, power-down modes, broadcast address 0x48 |
| `board: ads8332` | ADS8332 model on SPI:4 (`sim-env/tests/ads8332.lua`, `dnx.spi`): first frame after reset, manual channel select and CONVST, CFR read/write, INT polarity, auto trigger, auto channel select with TAG, DAC5571 outputs on channels 6 and 7, daisy chain, nap and deep power-down, software reset, SPI mode 2 |
| `board: mcp960x` | MCP9600 and MCP9601 models on I2C:2 (`sim-env/tests/mcp960x.lua`): device ID, TH/TD/TC and raw ADC data (NIST ITS-90 thermocouple functions), thermocouple type, input range, status flags, digital filter, shutdown and burst mode, alert outputs (comparator, interrupt, hysteresis), open and short circuit detection |
| `board: as5048b` | AS5048B model on I2C:2 (`sim-env/tests/as5048b.lua`): angle, AGC, diagnostics, magnitude, zero position, rotation, I2C address change, OTP programming |
| `board: a1335` | A1335 models on SPI:4 and I2C:2 (`sim-env/tests/a1335.lua`, `dnx.spi`): ANG, STA, ERR, XERR, TSEN, FIELD registers, field error flags, idle/run mode, extended access to SRAM and EEPROM (access code), soft and hard reset, invalid SPI frames |
| `board: ds28ec20` | DS28EC20 models on DS2482-100 at I2C:2 (`sim-env/tests/ds28ec20.lua`, `dnx.onewire`, owfs): scratchpad with CRC16, copy authorization, PF and BS flags, extended read memory, block protection (write, EPROM, lock), register page, manufacturer ID, owfs files, faults |
| `board: ads1100` | ADS1100 models on I2C:2 (`sim-env/tests/ads1100.lua`): power-up state, continuous conversions, data rates and gains (resolution, clipping), single conversion (ST/BSY, power-down), input from DAC5571 with VDD reference, general call reset |
| `board: ads1110` | ADS1110 model on I2C:2 (`sim-env/tests/ads1110.lua`): power-up state, continuous conversions with ST/DRDY (new data, data read before), data rates and gains (resolution, clipping), single conversion (power-down), input from DAC5571 with internal 2.048 V reference, general call reset shared with ADS1100 (also detached ADS1100) |
| `board: ads112c04` | ADS112C04 model on I2C:0 (`sim-env/tests/ads112c04.lua`): power-up state, WREG/RREG registers and reserved bits, RESET and general call reset (no ACK of detached device), single-shot conversion and DRDY/RDATA, conversion time of the data rate (20 SPS and 1000 SPS), differential input, gain 2, full-scale clipping, references (internal, AVDD), multiplexer (single-ended, monitor, shorted), temperature sensor (14-bit left justified), continuous mode with data counter, POWERDOWN and wake-up, WREG restarting an ongoing conversion |
| `board: drv8711` | DRV8711 model on SPI:5 (`sim-env/tests/drv8711.lua`, `dnx.spi`, GPIO port F): registers, indexer (STEP/DIR, RDIR, RSTEP, full step to 1/256 step), winding currents and ITRIP, stall detection (internal and external), faults and FAULTn, SLEEPn, RESET |
| `board: norflash` | NORFLASH driver on NOR flash models (W25Q16 with SFDP, MX25L8005 without SFDP in deep power-down, W25Q256 with 4-byte address, protected SST26VF016): detection, program without erase, skipped identical data, unaligned writes, unprotect, flatfs (`sim-env/tests/norflash.lua`) |
| `board: onewire` | ONEWIRE driver on 1-Wire master model on UART:6 with DS18B20 sensors (`sim-env/tests/onewire.lua`, luadnx `dnx.onewire`): reset, SEARCH ROM, ALARM SEARCH, MATCH ROM, strong pull-up of parasite sensor, hot-plug, shorted line |
| `board: onewire ds2482` | ONEWIRE driver on DS2482-800 (channels of one chip) and DS2482-100 (`sim-env/tests/onewire_ds2482.lua`): search by triplet, strong pull-up (SPU), alarm search, channel switching, `owscan`, shorted line, invalid configuration |
| `board: owfs` | owfs on DS2482-800 and UART masters (`sim-env/tests/owfs.lua`): directories of devices, common files, temperature (parasite power), cache and `uncached`, simultaneous conversion, resolution, alarm thresholds and `alarm`, hot-plug, mount options (`retries` with CRC errors, `resolution` stored in EEPROM); EEPROMs DS2431, DS2433 (`sim-env/models/ow_eeprom.lua`) and DS28EC20 (`sim-env/models/ds28ec20.lua`): memory and pages, partial write of rows, protection of pages and blocks (write protect, EPROM mode) |
| `board: net`     | network models on `/dev/eth` (`sim-env/tests/net.lua`, programs `ping`, `nc`): ping in both directions, UDP (echo, broadcast, sensor), TCP (echo, transfer in both directions, refused connection) |
| `board: mdns`    | `mdnsd`: announcement, answers to queries of host name and DNS-SD service, name resolving, goodbye at exit (`sim-env/tests/mdns.lua`) |
| `board: auth`    | `/dev/urandom`, accounts (`passwd`), logins of `telnetd`, `ftpd` and `mqtt_broker`, separate passwords of services, limit of failed logins (`sim-env/tests/auth.lua`) |
| `board: services` | `syslogd` (rotation, kernel log), `logger`, `logread`, `crond`, `crontab`, `mqtt_pub` and `mqtt_sub` with `mqtt_broker` (`sim-env/tests/services.lua`) |
| `board: hwtools` | hardware tools (`sim-env/tests/hwtools.lua`): `i2cdetect`, `i2cget`, `i2cset`, `gpioget`, `gpioset`, `spitool`, `flashtool`, `owscan`, `memtest` |
| `board: camera`  | DCI driver with OV2640 and OV5640 camera models configured by I2C (`sim-env/tests/camera.lua`): identification, frame size and pixel format, test image, JPEG, power down, reset |
| `board: bt817`   | BT817 (EVE) display controller model on SPI:3 (`sim-env/tests/bt817.lua`, `dnx.spi`): registers, command FIFO, display list (pixels of the rendered picture), bitmaps, widgets, `CMD_INFLATE`, interrupt, touch, tags |
| `board: w5500`   | W5500 driver (MACRAW) on W5500 model connected to Ethernet segment `lan2` of the simulator (`sim-env/tests/w5500.lua`, luadnx `dnx.eth`): ARP, ICMP and UDP echo of netdev model, RX memory wrap, MAC filter, link state, restart |
| `board: inet2`   | second network `inet1` of the TCP/IP stack on W5500 (segment `lan2`) next to `inet` on `/dev/eth`, both configured by `netmgr` (`sim-env/tests/inet2.lua`): network configured when its interface file is created, ping and TCP echo through both interfaces, routing by destination, link loss and recovery of W5500 |
| `board: adc`     | ADC driver of the simulator, voltages of channels set by the board (`sim-env/tests/adc.lua`, luadnx `dnx.adc`): read of file, resolution, oversampling, sample time, reference voltage, temperature sensor |
| `board: pwm`     | PWM driver of the simulator, settings of channels seen by the board (`sim-env/tests/pwm.lua`): value, limits of duty, configuration common for channels of timer, refused configurations, order of changes, release, ioctl requests (program `pwmtest` of `sim-env/testappset`) |
| `board: irq`     | IRQ driver of the simulator (`sim-env/tests/irq.lua`): line numbers and trigger configuration, edges of GPIO pins connected to lines (`irq.connect()`: trigger, pins driven by the system and by the board), counters set by the board, ioctl requests (program `irqtest` of `sim-env/testappset`): counter, configure, invalid arguments, software trigger, CATCH (timeout, wake-up, pending pulses, disabled line, killed process), release |
| `board: sdcard`  | SDSPI driver on SD card models (SDHC, SD v1), ext2 created by `mkext` (`sim-env/tests/sdcard.lua`) |
| `fstest: ext2 on sdspi` | `fstest` on ext2 file system of the SD card model (SDSPI driver) |
| `board: panel`   | board panel protocol: socket of `tools/simpanel.py`, output, input and control signals (`sim-env/tests/panel.lua`), LCD frame of `LTDC` driver and touch read from FT5336 model (`sim-env/tests/lcd.lua`) |
| `fstest: ramfs`  | `fstest` in `/tmp` |
| `hostfs: directories` | two host directories (`--hostfs host=... --hostfs aux=...`): mount by name, subdirectory read only, unknown name and `..` rejected (`sim-env/tests/hostfs.lua`) |
| `fstest: hostfs` | `fstest` in temporary host directory (`/host`) |
| `perm: users and files` | users and file permissions (`sim-env/tests/perm.lua`): `su`, `sudo`, `passwd`, permissions on ramfs, romfs, flatfs and FAT (mount options), root-only functions, kill of processes of other users |
| `fstest: fatfs`  | `fstest` on FAT partition of temporary disk image, checked by `fsck.fat` after test |
| `fstest: ext4fs` | `fstest` on ext4 partition of temporary disk image, checked by `e2fsck` after test |
| `fstest: flatfs` | partition formatted by `mkflatfs`, then `fstest` |
| `fsbench: flatfs` | `fsbench` (performance measurement) on flatfs partition: all measurements finished, device statistics, files removed; results with `--perf` |
| `fstest: flatfs (async,cache)` | `fstest` on flatfs mounted with options `async` (file size written by close, flush and sync) and `cache=8` (write-through block cache) |
| `fsbench: flatfs (async,cache)` | `fsbench` on flatfs mounted with options `async,cache=8` |
| `fstest: eefs`   | partition formatted by `mkeefs`, then `fstest` |
| `fstest: ext2 (mkext)` | partition formatted by `mkext -e 2`, then `fstest`, checked by `e2fsck` after test |
| `fstest: ext3 (mkext)` | partition formatted by `mkext -e 3 -j` (journal), then `fstest`, checked by `e2fsck` after test |
| `mkext: sizes and options` | areas of disk 6 not aligned to block group size formatted by `mkext` (ext2/3/4, journal, block sizes 1/2/4 KiB), mounted and modified by ext4fs, each area checked by `e2fsck` (`sim-env/tests/mkext.lua`) |
| `fstest: ext4 (mkext)` | `fstest` on the last area of `mkext` test (ext4, journal, 4 KiB blocks), checked by `e2fsck` |
| `blkdev: constraints` | block layer on host disk with emulated constraints (block size 512 B, buffer alignment 32 B): unaligned requests, bounce buffers (`sim-env/tests/blkdev.lua`) |
| `fstest: ext2 on blkdev` | `fstest` on ext2 file system of that disk, checked by `e2fsck` after test |
| `sdmmc: card, configuration` | common part of the SDMMC driver, card is host disk 7 (`sim-env/tests/sdmmc.lua`): configuration strings, initialization of the card again, transfers, file system on the card |
| `powerfail: power loss` | power loss during write emulated by the HOSTDISK driver (`sim-env/tests/powerfail.lua`): flatfs, ext3 and ext4 with journal interrupted at many points, mounted again and checked; the last image is checked by `e2fsck` |
| `crc: /dev/crc`  | CRC driver of the simulator (`sim-env/tests/crc.lua`, program `crctest` of `sim-env/testappset`) |
| `part: GPT, MBR, fdisk` | partition nodes of GPT disk (`/dev/sdb1`, `/dev/sdb-<name>`), `fdisk` on empty disk 5: GPT, names, delete, mounted partition, damaged primary GPT (backup GPT), damaged protective MBR, MBR, disk without partition table (partition 1 is the whole disk), release of disk (`sim-env/tests/part.lua`) |
| `crypt: luks1` | CRYPT driver and `cryptsetup` on host disk 8 with emulated constraints: format, wrong keys, key slots (added with measured iterations, destroyed), key file of configuration string, unaligned I/O, mounted volume not closed, benchmark (`sim-env/tests/crypt.lua`) |
| `fstest: ext2 on crypt` | `fstest` on ext2 in that volume; after the tests the volume is checked by libcryptsetup (`crypt: dnx volume in cryptsetup`: key slots, decrypted data checked by `e2fsck`) |
| `crypt: volume of cryptsetup` | LUKS1 volume formatted by libcryptsetup (aes-xts-plain64, ext2 created on the host) opened by passphrase of standard input, file read; `fstest` on it, checked by `e2fsck` after test (`tools/luks1.py`; skipped without libcryptsetup or libcrypto) |
| `crypt: cbc-essiv volume of cryptsetup` | volume of libcryptsetup (aes-cbc-essiv:sha256, hash sha1, binary key file), data compared by MD5 |
| `crypto: /dev/crypto` | `cryptotest`: CRYPTO driver by cryptodev API, known answers (FIPS-197, SP 800-38A, GCM test cases, RFC 2202/4231), errors of sessions, limit of sessions, multi-part hash, GCM tag check |
| `fwcrypt: verify and decrypt` | files of `tools/fwcrypt.py` (sizes around I/O chunk, carry of 128-bit CTR counter) verified and decrypted by `fwcrypt` (`/dev/crypto`), data compared on the host |
| `fwcrypt: rejected files` | damaged payload, header and signature, other signing or AES key, truncated and foreign files rejected, output file removed |
| `fstest: romfs`  | `fstest -r` (read tests and read-only checks) on romfs image with reference data (`fstest_ref.py`, `mkfpkg.py`) |
| `fstest: romfs compressed` | the same on image with compressed files and identical files stored once (`mkfpkg.py -c -l`), mounted with full check (`validate`) |
| `fstest: romfs compr. encr.` | the same on compressed and encrypted image with 32 KiB blocks (`mkfpkg.py -c -l -e -b 32768`) |
| `romfs...: text` | MD5 of compressible text file and its copy (link with `-l`) of each romfs image (`md5sum`) |
| `romfs...: links` | image created with `-l` contains links (checked in image by `simtest.py`), link has own mode, UID and GID (`ls`) |
| `romfs: damaged link` | image with link to itself (CRCs correct): link not readable without check, other files readable, `mount ... validate` fails |
| `udstest`        | Unix domain sockets |
| `perf: stress`   | stress tests of threads, heap, synchronization objects and processes (`perf -s`) |
| `perf: syscall misuse` | system calls with invalid arguments and random misuse |
| `initsys: ...`   | service manager: dependencies, units of mounted file system, conditions, restart of services, `initctl`, check of units, reboot, shutdown, emergency shell |
| `wdg: system reset` | watchdog which is not reset restarts the system (separate simulator) |
| `dsh: pipeline`  | shell pipeline finishes when the writer ends (EOF of pipe) |
| `tar: ...`       | `tar`: archives created by dnx checked by Python `tarfile`, archives of Python (GNU, pax, gzip) extracted by dnx, list and selected members, pipe between two `tar`, unsafe paths (`..`, `/`) |
| `tools: ...`     | `find`, `sha256sum`, `head`, `tail` (also `-f`), `wc`, `mv`, `ps`, `kill` compared with Python, `sb` and `rb` (YMODEM) |
| `hexed: ...`     | hex editor `hexed` controlled by keys: edit, search, undo, fill, save, read-only mode |
| `tty: ...`       | window size of terminal used by `top`, scroll of `top`, full command lines |
| `appsets: testappset` | other appset linked with the simulator (`appsettest`): libc, threads, child process, search order of programs, start by path, files of `appsetfs` |
| `appsets: stack depth` | stack size of programs and threads changed by `__PROGRAMS_STACK_LIST__` (`stacktest`) |
| `appsetfs: mount/umount` | appset mounted and unmounted from the shell, appset mounted twice refused |
| `kernel: descriptors` | `desctest` (test appset): types and owners of descriptors, descriptor of closed object |
| `kernel: socket options` | `sockopttest` (test appset): `setsockopt()`, `getsockopt()` of INET and UDS sockets |
| `vfs: read/write modes` | `rwmodetest` (test appset): read modes of FIFO, write modes of UART |
| `drvset: ...`    | drvset partition: example driver, image with incorrect header rejected |
| `fstest: dsramfs (drvset)` | `fstest` on the file system of the drvset partition |
| `libc: stdio`    | `stdiotest` (test appset): buffering of regular files, `setvbuf()` modes and user buffer, `fseek()`/`ftell()`, update mode, `ungetc()`, `fgets()`, big blocks, `fflush(NULL)`, flush at return from `main()` and `exit()`, EOF of closed pipe, `flockfile()` with threads |
| `usbh`           | USB host: pendrive (USB/IP), ext2 and FAT, errors, disconnection, partitions, card reader, serial adapters (CDC-ACM, FTDI, CP210x, CH340, PL2303), keyboard, mouse, gamepad, hubs, all functions of the USBD driver |
| `usbd`           | USB device: enumeration, serial ports, HID, reconnection, disks (USB/IP) |
| `inettest`       | TCP/IP (only with `--tap`) |
| `wireguard`      | WireGuard interface configured by `netmgr`, client `tools/wgpeer.py`: handshake, PSK, incorrect, repeated and random packets, load, reload (only with `--tap`) |
| `uptime wrap: ...` | separate simulator started by `--uptime` 20 s before 2^32 ms: uptime after the wrap, network of the board (`net.lua`), `udstest`, `perf -s` executed after 32-bit millisecond counters wrap |
| no crash/panic   | no APP CRASH or KERNEL PANIC during tests |

```
make test-sim
make test-sim SIMTEST_OPTS="--tap tap0"          # also network tests
make test-sim SIMTEST_OPTS="--tap tap0 --perf"   # also network measurements
make test-sim SIMTEST_OPTS="ext4"                # only tests which name contains text
make test-sim SIMTEST_OPTS="--iostat"            # block device statistics of file system tests
python3 tools/simtest.py -h                      # all options (e.g. -v, --keep)
python3 tools/simtest.py --no-dnx --suite projects/<name>/sim-env   # tests of a project
make test-sim-inethw                             # TCP/IP stack on hardware sockets instead of lwIP
```
Exit status is 0 when all executed tests passed, the simulator output is saved
in `build/example/simtest.log`. Models, boards and tests of a project are kept
in `projects/<name>/sim-env` with the list of tests `simtest.toml`, not in
`sim-env` (see "Models and tests of a project" in `sim-env/README.md`). FAT and ext4 tests require `dosfstools` and
`e2fsprogs` (installed in the Docker image), otherwise are skipped (ext2 and
ext3 tests are executed, only `e2fsck` check is skipped). All tests
take about 20 minutes (the longest ones are tests of USB host and stress tests),
so during development only selected tests are usually executed.

Other tests:
- `make test-sim-inethw` – TCP/IP stack on hardware sockets (`sim-env/inethw`):
  `inettest` on the HOSTNET driver, W5500 model in the socket mode (polling and
  INTn pin),
- `make test-sim-mini` – appset mode 2 (single application),
- `make test-drvset` – drvset partitions built and checked with a test kernel (no
  hardware needed),
- tests on real boards: `tools/hiltest.py`, see `projects/hil/README.md`.

# Memory layout
There is many possibilities of memory layout configuration. The simplest is when
whole flash is used for operating system and application set (with or without
romfs file system). More complicated is when one want to use additionally custom
boot loader or boot loader based on dnx RTOS application set (that kind of boot loader
looks similarly to application).

Microcontrollers' flash memory is divided to several sectors mostly of the same size
(in some microcontrollers it is not a case). Groups of sectors (or at least single
sector) can be treated as partitions. Each partition has different purpose, e.g.
there can be partition for operating system, application set or read-only data.
Using dnx RTOS workspace there is possibility to install only selected partition
instead of install whole flash by programmer or boot loader. Also selected partition
can be compiled separately if dependencies are met.

In general there is possibility to configure partitions at any flash address, but
the problem could occur when user want to program partitions separately - flash
memory can be erased only by sectors. If partition borders are in the middle of
sector then single sector erase affects both partitions and application or
operating system could be erased and broken.

## Basic flash layout
In this layout there are three partitions:

- operating system
- application set
- romfs

There is possibility to reduce number of partitions to two but it is nice to have
romfs, because that file system is connection between build environment and
runtime environment, in general it is easy way to share files between PC and
microcontroller. That file system can be used to store configuration or display data
in easy way; it means that application can open file and use it as regular file.
There is not need to create special flash tables to store files.

```
            CPU Flash memory
            +---------------------------+ sector 0   ---+
            | dnx RTOS                  |               | dnx RTOS partition
            | (kernel)                  | sector 1   ---+
            +---------------------------+ sector 2   ---+
            |                           |               |
            |                           |               |
            | application set           |               |
            | (appset)                  |               | application set partition
            |                           |               |
            |                           |               |
            |                           | sector 8   ---+
            +---------------------------+ sector 9   ---+
            | romfs                     |               | romfs partition
            +---------------------------+            ---+
```

### Example: STM32H747I-DISCO (`stm32h747i-disc1.bsp`)
The STM32H747XI microcontroller has 2 MiB of internal flash divided into two
banks, 8 sectors of 128 KiB each (16 sectors in total, `0x08000000`–`0x081FFFFF`).
In this configuration there is no boot loader – the kernel is started directly
after reset. The romfs partition is placed between the kernel and the
application set, so the application set occupies the whole second bank.

```
 0x08000000 +---------------------------+ sector 0   ---+
            |                           |               |
            | app-kernel       512 KiB  |               |
            |                           | sector 3      |
 0x08080000 +---------------------------+ sector 4      | bank 1
            |                           |               |
            | app-romfs        512 KiB  |               |
            |                           | sector 7      |
 0x08100000 +---------------------------+ sector 8   ---+
            |                           |               |
            |                           |               |
            | app-appset      1024 KiB  |               | bank 2
            |                           |               |
            |                           | sector 15     |
 0x08200000 +---------------------------+            ---+
```

| Partition  | Address      | Size     | Sectors | Configuration key |
|------------|--------------|----------|---------|-------------------|
| app-kernel | `0x08000000` | 512 KiB  | 0–3     | `config/app-kernel/custom_linker_script.h` (`flash` region) |
| app-romfs  | `0x08080000` | 512 KiB  | 4–7     | `config/app-romfs/config.h` (`__ROMFS_ADDRESS__`, `__ROMFS_SIZE__`) |
| app-appset | `0x08100000` | 1024 KiB | 8–15    | `config/app-appset/project/project_flags.h` (`__PROJ_APPSET_TABLE_ADDRESS__`, `__PROJ_APPSET_TABLE_SIZE__`) |

The size of the romfs partition (`__ROMFS_SIZE__`) is checked by the build: a
bigger image is an error (0: not checked).

The addresses have to be consistent between parts:

- `__PROJ_APPSET_TABLE_ADDRESS__` in `config/app-kernel/project/project_flags.h`
  and `config/app-appset/project/project_flags.h` must be equal (`0x08100000`),
  also `__PROJ_APPSET_TABLE_SIZE__` in bytes (`1048576`; the kernel shows it as
  size of `appsetfs` with the main appset),
- `__LIBC_DNX_RTOS_ADDRESS__` in `config/app-appset/project/project_flags.h`
  must be equal to the kernel address (`0x08000000`),
- the application mounts romfs from `__ROMFS_ADDRESS__` (`0x08080000`): it is the
  default address of `initsys`, other address and size are given by its option
  `--romfs` in `__OS_INIT_PROG__` (see `romfs/app/README`).

The whole flash is programmed by:
```
make build-app
make install-app        # or install-app-kernel, install-app-appset, install-app-romfs
```

## Flash layout with boot loader and application
In this layout there are boot loader section and application section (set of partitions).
The boot loader section contains operating system and application set partitions.
The application section contains operating system, application set and romfs
partitions.

The boot loader is a regular dnx RTOS system (`btl-kernel`) with its own
application set (`appset/btl`) that contains only the `bootloader` program. It is
started after reset, can update the application from a package and then jumps to
the application.

### Example: STM32H747I-DISCO (`stm32h747i-disc1_with_btl.bsp`)
The STM32H747XI microcontroller has 2 MiB of internal flash divided into two
banks, 8 sectors of 128 KiB each (16 sectors in total, `0x08000000`–`0x081FFFFF`).
All partition borders are placed at sector borders, so each partition can be
erased and programmed independently.

```
 0x08000000 +---------------------------+ sector 0   ---+
            | btl-kernel       256 KiB  | sector 1      |
 0x08040000 +---------------------------+ sector 2      | boot loader section
            | btl-appset       256 KiB  | sector 3      | (bank 1)
 0x08080000 +---------------------------+ sector 4   ---+
            |                           |               |
            | app-kernel       512 KiB  |               |
            |                           | sector 7      |
 0x08100000 +---------------------------+ sector 8      | application section
            |                           |               | (bank 1 + bank 2)
            | app-appset       768 KiB  |               |
            |                           | sector 13     |
 0x081C0000 +---------------------------+ sector 14     |
            | app-romfs        256 KiB  | sector 15     |
 0x08200000 +---------------------------+            ---+
```

| Partition  | Address      | Size    | Sectors | Configuration key |
|------------|--------------|---------|---------|-------------------|
| btl-kernel | `0x08000000` | 256 KiB | 0–1     | `config/btl-kernel/custom_linker_script.h` (`flash` region) |
| btl-appset | `0x08040000` | 256 KiB | 2–3     | `config/btl-appset/project/project_flags.h` (`__PROJ_APPSET_TABLE_ADDRESS__`, `__PROJ_APPSET_TABLE_SIZE__`) |
| app-kernel | `0x08080000` | 512 KiB | 4–7     | `config/app-kernel/custom_linker_script.h` (`flash` region) |
| app-appset | `0x08100000` | 768 KiB | 8–13    | `config/app-appset/project/project_flags.h` (`__PROJ_APPSET_TABLE_ADDRESS__`, `__PROJ_APPSET_TABLE_SIZE__`) |
| app-romfs  | `0x081C0000` | 256 KiB | 14–15   | `config/app-romfs/config.h` (`__ROMFS_ADDRESS__`, `__ROMFS_SIZE__`) |

The addresses have to be consistent between parts:

- the kernel must know where its appset is placed – `__PROJ_APPSET_TABLE_ADDRESS__`
  in `config/<x>-kernel/project/project_flags.h` must be equal to the address
  of the appset (`0x08040000` for the boot loader, `0x08100000` for the
  application), `__PROJ_APPSET_TABLE_SIZE__` to its size in bytes,
- the appset must know where its kernel is placed – `__LIBC_DNX_RTOS_ADDRESS__`
  in `config/<x>-appset/project/project_flags.h` (`0x08000000` for the boot
  loader, `0x08080000` for the application),
- the boot loader starts the application from the `app-kernel` address
  (`APP_BASE_ADDRESS` in the `bootloader` program),
- the application has to mount romfs from `__ROMFS_ADDRESS__` (`0x081C0000`):
  the address and size are given by the option `--romfs` of `initsys` in
  `__OS_INIT_PROG__` of `config/app-kernel` (when `initd` is used: in its source,
  see `romfs/app/README`).

The RAM (AXI SRAM, SRAM1–4, ITCM, DTCM and backup SRAM) is not partitioned –
the boot loader and the application use the same regions, because only one of
them is running at a time.

### Boot sequence
1. After reset the CPU starts `btl-kernel` from `0x08000000`, which runs the
   `bootloader` program from `appset/btl`.
2. The boot loader initializes basic drivers and mounts the SD card
   (`/dev/sd0p1`, FAT) at `/sd`.
3. If the update package `/sd/vendor/example-app.fpkg` exists, the boot loader
   extracts the `manifest` file from it and executes it as a TCL script.
   The manifest (`dist/manifest`) describes which images from the package
   are written to which addresses:
   ```
   flash_erase 0x08080000 [get_file_size "/app-kernel.bin"]
   flash_write "/app-kernel.bin" 0x08080000

   flash_erase 0x08100000 [get_file_size "/app-appset.bin"]
   flash_write "/app-appset.bin" 0x08100000

   flash_erase 0x081C0000 [get_file_size "/app-romfs.bin"]
   flash_write "/app-romfs.bin" 0x081C0000

   fpkg_extract "/manifest" "/sd/manifest"

   puts "DONE"
   ```
   `flash_erase` erases only the sectors needed for the image. Available
   commands: `flash_erase`, `flash_write`, `qspi_flash_erase`,
   `qspi_flash_write`, `get_file_size`, `fpkg_extract`, `remove`, `mkdir` and
   `rename`. Internal flash commands can access only the application section
   (`0x08080000`–`0x081FFFFF`), so the boot loader cannot overwrite itself.
   After the update the package is renamed to `example-app.fpkg.bak`, so it is
   not installed again at next start.
4. The boot loader unmounts the SD card and jumps to the application reset
   vector stored at `0x08080000`. If the application partition is empty (erased
   flash) the boot loader stops and waits.

The update package is created by `make build-app` (`build/example/example-app.fpkg`;
copy it to `vendor/` on the SD card) from the content of the `dist` directory (manifest and other files) and the
application binaries (`app-kernel.bin`, `app-appset.bin`, `app-romfs.bin`).

### Programming
Whole flash (boot loader and application) can be programmed by:
```
make build-all
make install
```
Later, during application development, only the application section (or a
single partition of it) can be programmed, the boot loader stays untouched:
```
make build-app
make install-app        # or install-app-kernel, install-app-appset, install-app-romfs
```
