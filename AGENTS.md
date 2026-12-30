# AGENTS.md — dnx RTOS workspace

Guidance for AI coding agents working in this repository. Read it before
changing code, configuration or build scripts.

## What this repository is

`dnx-rtos-workspace` is a reference/multi-project workspace for **dnx RTOS** —
a Unix-like OS layer on top of FreeRTOS for 32-bit microcontrollers (STM32
F1/F3/F4/F7/H7, RP2040 `rp20xx`). The workspace holds several projects
(`projects/<name>/`, selected by `make PROJECT=<name>`, default `example`), each
builds several flash partitions that can be built and flashed separately. The
example project (`projects/example`, paths below are relative to it):

| Partition     | Sources                         | Config               |
|---------------|---------------------------------|----------------------|
| app kernel    | `kernel/` (git submodule)       | `config/app-kernel/` |
| app appset    | `appset/app/`                   | `config/app-appset/` |
| app romfs     | `romfs/app/`                    | `config/app-romfs/`  |
| bootloader kernel | `kernel/` (same submodule)  | `config/btl-kernel/` |
| bootloader appset | `appset/btl/`               | `config/btl-appset/` |

The default configuration targets **stm32h7** (`__CPU_ARCH__` in
`config/*/project/project_flags.h`).

## Directory map

- `kernel/` — **git submodule** (`dnx-rtos-kernel`). Kernel, drivers, file
  systems, network, CPU ports, FreeRTOS. Changes here are committed in the
  submodule repository, not in the workspace.
  - `src/kernel/` core (process, syscalls, kworker, FreeRTOS + ports)
  - `src/drivers/<name>/` drivers: `<name>_ioctl.h`, `Makefile`, and per-arch
    subdirs (`noarch/`, `stm32f4/`, …)
  - `src/fs/<name>/` file systems (ramfs, romfs, fatfs, ext4fs, eefs, flatfs,
    procfs, appsetfs, hostfs, owfs), `vfs.c`, `pipe.c`
  - `src/net/` (inet, cannet, sipc, uds), `src/usb/` (TinyUSB, OTG), `src/mm/`, `src/cpu/<arch>/`
  - `src/include/` internal kernel headers (`drivers/driver.h`, `fs/fs.h`, …)
  - `config/` default kernel config (projects override it via `config/app-kernel`)
  - `tools/` configtool-cli (Lua), `mkfpkg.py`, `syncdir.py`, helper scripts
- `projects/<name>/` — a project: `project.mk` (Makefile of the project: settings,
  include of `tools/workspace.mk`, targets in `target_*.mk` of the project),
  `config/` (configurations, see below), `appset/<name>/`, `romfs/<name>/`,
  `dist/`, `bsp/`. Projects of the workspace: `example` (reference: app,
  bootloader, simulator) and `hil` (tests on real boards, `tools/hiltest.py`,
  configuration only in `bsp/`, imported before the build).
- `projects/example/appset/app/`, `projects/example/appset/btl/` — user-space
  application sets (only programs and libraries, built by `tools/appset`; the
  simulator appset is built from `appset/app` with `config/sim-appset`)
  - `programs/<prog>.mk` pulls in a program of `packages/<source>/apps/`;
    `programs/<prog>/` program specific to this appset (`initd`, `siminit`,
    `bootloader`)
  - `libs/<lib>.mk` pulls in libraries of `packages/<source>/libs/`; `libs/liblocal/` local lib
- `tools/appset/` — appset build base: `Makefile` (`APPSET_DIR`, `CONFIG_DIR`,
  `BUILD_DIR`), default appset configuration `config/`, `addapps.sh` (generates
  program registration), `find_global_vars.sh`, `memory_layout.ld`,
  `appsetedit.lua` (appset editor: adds/removes `.mk` files of packages,
  `make edit-<project>-app-appset`, see `tools/appset/README.md`).
- `tools/romfs/` — ROMFS build base: `Makefile` (`ROMFS_DIR`, `CONFIG_DIR`,
  `BUILD_DIR`) and default ROMFS configuration `config/`.
- `tools/drvset/` — drvset build base (drivers built separately from the
  kernel, flash partition): `Makefile` (`DRVSET_DIR`, `CONFIG_DIR` = kernel
  configuration, `BUILD_DIR`, `check` target; modules `DRVSET_MODULES`,
  file systems `DRVSET_FILESYSTEMS`), `ldregion.awk`,
  `drvset_check.py` (offline check against kernel image), example driver
  `example/`, tests `test/`; ABI parts are in `kernel/src/drvset/`. Top-level
  targets `build-app-drvset`, `test-drvset`.
- `packages/<source>/` — packages (programs and libraries) shared by appsets
  and projects; source `dnx` = packages of dnx RTOS (synchronized with the
  workspace), other sources are own packages of projects. Each package has
  `pkg.lua` (description, category, dependencies: `depends` libraries).
- `packages/dnx/apps/` — programs shared by appsets, one directory per program
  (`Makefile.in`, `pkg.lua` + sources).
- `packages/dnx/libs/` — libraries shared by appsets: `libc` (the dnx user-space
  libc: `stdio.h`, `dnx/misc.h`, `dnx/os.h`, `dnx/thread.h`, …), `bs`, `lua`,
  `zlib`, `llist`, `fpkg`, `crc`, `md5`, `sha*`, `http-parser`, `libmqtt`, `auth`
  (accounts like in Linux: public `passwd` file
  `name:x:uid:gid:description:home:shell` and secret `shadow` file
  `name:hash:services`, several shadow lines of a user are separate passwords
  of services: `shell` (login on console, su), `telnet`, `ftp`, `mqtt`,
  `sudo`; used by telnetd, ftpd, mqtt_broker, login, passwd, su, sudo, id,
  whoami, dsh), …
- `projects/<name>/config/` — the actual configuration of each partition of the
  project (see below); names end with the type: `*-kernel`, `*-appset`, `*-romfs`.
- `projects/<name>/bsp/` — exported board configurations (`*.bsp`, keys
  `config/<name>/...` relative to the project), applied with `tools/bsp_import.sh`
  to the project of the BSP file (directories of the BSP are reset to defaults
  before import; other location of the file: `PROJECT_DIR=...`);
  `projects/example/bsp/posix-sim.bsp` holds the simulator configuration
  (`config/sim-*`). `tools/bsp_export.sh <bsp> ["app*|btl*"]` exports selected
  directories, each optimized for its own `__CPU_ARCH__`; `tools/config_sync.sh`
  re-syncs configs of all projects (values kept, new flags added) and their BSPs
  (imported/exported in a temporary directory) with the defaults (run it after
  adding a configuration flag; arguments: BSP files applied at the end).
- `tools/workspace_sync.py` (`make workspace-sync`) updates a project based on
  the workspace by its definition `utils/workspace_sync.toml` (example
  `tools/workspace_sync.toml`): files (`[[sync]]` mirror/update with
  include/exclude), kernel (git detached HEAD or copy), config_sync with BSPs
  of the project; never creates branches.
- `projects/<name>/romfs/<name>/` — files packed into the ROMFS image (owner and modes of files
  set by `config/*-romfs/config.h`: `__ROMFS_UID__`, `__ROMFS_GID__`,
  `__ROMFS_FILE_MODE__`, `__ROMFS_DIR_MODE__` and exceptions
  `__ROMFS_PERMISSIONS__` "path:mode[:uid[:gid]] ..." (entries separated by
  spaces, path characters encoded as in URL: `%20` space, `%3A` colon), paths in the image,
  e.g. `/shadow` of the image mounted in `/etc`; `__ROMFS_SIZE__`: partition
  size, bigger image fails the build). romfs finds the image in the partition
  by its header: initd gives the whole partition to MEMBLOCK and mounts it
  (erased partition: mount error), `df` shows free space of the partition.
- `sim-env/` — POSIX simulator environment: board models (`boards/`), device
  models (`models/`), tests and demos executed in dnx (`tests/`, `demos/`),
  pages of the board panel (`panel/`); API in `sim-env/README.md`.
- `projects/<name>/dist/` — manifest for the `.fpkg` update package.
- `tools/` — workspace tools: Dockerfile, flashing (`flash.sh`, `runocd.sh`),
  linker-script generator, BSP import/export, simulator tests (`simtest.py`)
  and board panel (`simpanel.py`). Scripts of the user project go to `utils/`,
  not here (`tools/README.md`).
- `utils/` — scripts and tools of the user project.
- `guide/` — user guides of features spanning the kernel, programs and PC tools
  (`crypt.md`: LUKS1 volumes, `fwcrypt.md`: encrypted firmware files; index
  `guide/README.md`). New guides of this kind go here (listed in the index);
  documentation of one directory stays in its `README.md`, of a driver in its
  `*_ioctl.h`.
- `build/` — output (git-ignored): images and build directories of appsets and
  romfs of projects (`build/<project>/<config name>/`). Never edit or commit.

## Build environment

Builds require `arm-none-eabi-gcc` 10.3-2021.10, GNU make, `srec_cat`,
Python 3, Lua 5.4+ with LuaFileSystem and `dialog` (configtool). The supported environment is the
Docker image defined in `tools/Dockerfile`:

```sh
cd tools && ./build_docker_image.py      # once: build the image
./run_container.py                        # interactive shell in the container
./run_container.py make build-app         # run one command in the container
```

`run_container.py` creates the container on its first call and then always
opens an interactive shell, ignoring any arguments. A command passed as
arguments runs only once the container already exists. After running it, the
script stops the container, unless the container was already running (e.g. an
interactive shell in another terminal), then only the command is run. Only the project directory is mounted, plus the
workspace and kernel directories of `utils/workspace_sync.toml` (`path`) outside
the project, at the paths seen by `tools/workspace_sync.py`; an existing
container without them gets a warning (remove it to create it again). The image
needs network access to Docker Hub,
developer.arm.com and sourceforge.net.

If the toolchain is not available in your environment, do not try to install a
different GCC version or "fix" the Makefiles to work around it — say that the
build could not be verified.

## Build commands (top-level `Makefile`)

The top-level `Makefile` of the workspace selects the project (`PROJECT`,
default `example`, `PROJECT_DIR = projects/<PROJECT>`) and includes its
`project.mk`. `project.mk` belongs to the project (settings and own targets) and
includes the core `tools/workspace.mk` (macros, `test-drvset`, `help`,
`clean`) and the targets of the project, which belong to the project: in
`example` `projects/example/target_app.mk` (`app-*`),
`projects/example/target_btl.mk` (`btl-*`, with app also `build-all`,
`install`), `projects/example/target_sim.mk` (`build-sim*`, `run-sim*`,
`config-sim-*`) and `projects/example/target_test_sim.mk` (`test-sim`, needs
`target_sim.mk`); `hil` has its own copy of `target_app.mk`. Other projects
copy these files and edit them, so logic shared by projects goes to the macros
of the core (`build_drvset`, `check_drvset`, `merge_hex`, `dist_files`,
`dist_pack`, ...) and the targets only call them. The core must work without
the targets of the projects (do not use their variables or targets there).
Change the core only for
workspace features; project targets go to `project.mk` or `target_*.mk` of
the project (`help ::` / `clean ::` rules extend help and cleaning).

```sh
make help               # list targets
make build-app          # app kernel + appset + romfs -> build/example/example_app.hex, example-app.fpkg
make PROJECT=hil build-app   # other project (outputs build/hil/)
make build-hil-app           # the same: <verb>-<project>[-<rest>] runs <verb>[-<rest>] of the project
# product of several projects: targets of projects/<product>/project.mk run
# $(call project_make, <project>, <targets>[, PRODUCT_DEFS="..."]) (outputs build/<project>/)
make build-btl          # bootloader kernel + appset
make build-all          # bootloader + application in one hex
make build-app-kernel   # single partition (also build-app-appset, build-app-romfs, build-btl-*)
make clean               # kernel and build/ (all projects, HIL copies build/hil-run, logs build/hil-logs)
make install[-app|-btl|-app-kernel|-app-appset|-app-romfs]   # flash via OpenOCD/GDB
make config-app-kernel  # interactive configtool (also config-app-appset, config-btl-*)
```

Notes:
- The kernel is shared by app and bootloader; `build-*-kernel` always cleans
  the kernel first and builds it with `CONFIG_DIR=../projects/<project>/config/<name>`
  (`CONFIG_ROOT` of `tools/workspace.mk`); projects share `kernel/build`, so they
  are built one after another.
- Kernel build exports generated ioctl headers to `build/<project>/ioctl/`
  (libc includes `__LIBC_IOCTL_REQUEST_FILE__` `"../ioctl/ioctl_requests.h"`,
  relative to the appset build directory `build/<project>/<name>`).
- Appset build (`make -C tools/appset all APPSET_DIR=<appset>
  CONFIG_DIR=projects/<project>/config/<name> BUILD_DIR=build/<project>/<name>`,
  relative paths are relative to the workspace) runs `addapps.sh`, which
  generates `program_registration.c`, the program Makefile and the linker script
  in `build/<project>/<name>/program/`. Do not
  hand-edit generated files. Do not add Makefiles, configuration or scripts to
  appset directories: everything common belongs to `tools/appset`.
- Appset modes (`__OS_APPSET_MODE__` of the kernel configuration, README
  "Appset modes"): 0 separate partition, 1 appset linked with kernel, 2 single
  application. `tools/workspace.mk` reads the mode (`appset_mode`,
  `appset_linked`, `appset_part`) and in modes 1 and 2 `build_kernel` /
  `build_sim_kernel` build the appset(s) first (`kernel_ioctl`: `make -C kernel
  ioctl`, then `tools/appset` with `APPSET_MODE`: `appset.o`, `appset.syscalls`)
  and link them with the kernel (`APPSET_OBJ`, `APPSET_SYSCALLS`);
  `build_appset`/`build_sim_appset` with the kernel configuration as the last
  argument only report it, `appset_part` drops the appset partition from merged
  hex files and update packages, `appset_part_check` stops install of the
  appset partition. New macro arguments are optional (target files of other
  projects work in mode 0). `APPSET_MODE=<n>` on the make command line
  overrides the mode (kernel built with a copy of the configuration in
  `build/<project>/kconfig/<name>`, `kernel_config_dir`), used by tests: `make
  test-sim APPSET_MODE=1` (all simulator tests, appset linked) and `make
  test-sim-mini` (mode 2, `projects/example/appset/mini` program `minitest`,
  build in `build/<project>/sim-mini`). `KERNEL_FLAGS="__FLAG__=<value> ..."`
  overrides any flags of the kernel configuration in the same way, used by
  `make test-sim-inethw`: TCP/IP stack on hardware sockets (`kernel/src/net/inethw`,
  `__ENABLE_TCPIP_HW_SOCKETS__`) instead of lwIP, build in
  `build/<project>/sim-inethw`, tests `sim-env/inethw` (network `inet`: driver
  HOSTNET, `inet1`: W5500 model in the socket mode). Run it after changes of
  `net/inethw`, `class/sockif.h`, `w5500` or `hostnet`.
- `install*` and `config-*` targets need hardware / an interactive terminal —
  do not run them unless the user asks.
- Static analysis: `make check` inside `kernel/`, `make -C tools/appset check`
  / `checkprog` with `APPSET_DIR=projects/example/appset/app CONFIG_DIR=projects/example/config/app-appset`
  (cppcheck).
- `kernel/tools/tests.sh` builds the kernel for all test configurations in
  `kernel/tools/test_bsp/` and restores the kernel's default `config/`.
- `make test-drvset` (`tools/drvset/test/test.sh`) builds the test kernel
  (`config/app-kernel` of the project + drvset and IRQ), drvset partitions (example, test
  drivers, negative tests) and checks them by `tools/drvset/drvset_check.py`
  (no hardware); output in `build/drvset-test`.

## POSIX simulator

- `make build-sim` builds dnx RTOS as a Linux program `build/example/dnx-sim`
  (kernel `__CPU_ARCH__ posix`, configs `config/sim-kernel`, `config/sim-appset`,
  `config/sim-romfs`, init program `siminit`). `make run-sim` starts it.
- Toolchain: `i686-unknown-linux-musl-` (static 32-bit executable). The kernel
  and appset assume 32-bit pointers, so the simulator is always built as i386.
  dnx code is compiled with `-funsigned-char` (the same `char` as on ARM).
- Debugging: the simulator runs in its terminal, `make attach-sim` attaches
  gdbserver (localhost:2345) to it (a program started by gdbserver is not in the
  terminal foreground and stops on `tcsetattr`), Eclipse `tools/dnx-sim.launch`;
  gdb must pass SIGALRM (tick), SIGUSR1 (task switch), SIG33/SIG34 (musl) and
  SIGQUIT (Ctrl+\ terminates) without stopping (`handle <sig> nostop noprint pass`).
  On Windows/macOS (no host network) `run_container.py` publishes port 2345.
- Kernel parts: `src/cpu/posix` (`cpuctl.c`, `host/host.c`), FreeRTOS port
  `src/kernel/dnx-ports/GCC/Posix`, drivers `uart/posix`, `gpio/posix`,
  `i2c/posix`, `spi/posix`, `ltdc/posix`, `eth/posix`, `sdmmc/posix` (low level
  driver of common `sdmmc.c`: card is the host disk of key `host_disk`), `hostdisk/posix`
  (optional emulated block size and buffer alignment constraints for tests of
  the block layer), `rtc/posix` (host clock + offset), file system `fs/hostfs` (host directories selected by
  `--hostfs <name>=<dir>`, mount source `host://<name>[/subdir]`, `siminit` mounts
  `host` in `/host`; paths cannot leave the directory). Files using host headers are listed as `CSRC_HOST` and
  compiled without dnx `lib/` headers (dnx redefines `pid_t`, `time_t`,
  `struct timeval`, ...). The only interface between both sides is
  `src/cpu/posix/host/host.h` (basic C types only). Host calls are short,
  non-blocking and executed in the critical section (`lock()`: the function
  name is kept, Ctrl+\ prints the running process and its blocked host call;
  termination signals are not blocked by the port, so a blocked host call does
  not prevent termination). `--uptime <ms>` sets the initial uptime (dnx tick
  counter, not FreeRTOS tick) for tests of 32-bit millisecond counters wrap
  (simtest "uptime wrap"). Timeouts of board conditions use `CLOCK_MONOTONIC`.
  Board requests (I2C/SPI) never wait without limit (mutexes locked with the
  request timeout); `request timeout` shows the reason and the work of the board
  thread (e.g. `board does not respond, board thread: timers of models for 5003 ms`).
- `--uart <n>=pty[:<link>]|<device>|board` connects UART0..15 to PTY, host
  serial port or board model (UART0 is the simulator terminal by default).
  `uart/posix` sends data in chunks (writer or service thread), host writes
  are non-blocking except the simulator terminal. `siminit` initializes
  `/dev/ttyS1..15` (raw, no shell). UARTs not selected by `--uart` can be
  attached by board scripts (`uart.attach("UART:1", dev)`, `"UART:<n>"` =
  `/dev/ttyS<n>`): `board.c` keeps RX/TX FIFOs with reception times
  (transmission time from baud rate and frame configured by the system, 10 ms
  transmitter window for the 5 ms polling of `uart/posix`, receiver overrun
  after 200 ms), the configuration is passed to the model
  (`dev:configure(cfg)`), data to the model by `dev:receive(data)`, from the
  model by `uart.send()`. Model of GPS: `sim-env/models/nmea_gps.lua`.
- `--usbip [<ip>:]<port>` makes the USB device (`usbd/posix`, USBD driver)
  available by the USB/IP protocol (TCP server in `host.c`, the bus is a service
  thread of `usbd/posix/usbd_lld.c`); tests `usbd: ...` of `simtest.py` are the
  USB host (`tools/usbip_host.py`), Linux attaches it by `usbip attach`.
- `--usbip-attach [<ip>:]<port>[/<busid>]` connects a device of the USB/IP server
  to the USB host (`usbh/posix`, USBH driver, client in `host.c`): simulated
  pendrive, serial adapters, keyboards and mice of tests `usbh: ...` (`tools/usbip_device.py`, faults of the device by
  `fault()`) or a device of Linux exported by `usbipd`.
- `--tap <name>` connects `eth/posix` (`/dev/eth`, frames via
  `/dev/net/tun`, software MAC filter) to the host TAP interface; `siminit`
  starts `netmgr --daemon /etc/netmgr.conf` (ROMFS content `romfs/app`
  is shared with the application, `config/sim-romfs` sets image parameters;
  network 192.168.77.0/24, system 192.168.77.2). Board scripts attach
  Ethernet models (`eth.attach(dev)`, `dev:receive(frame)`, `eth.send()`):
  `host.c` connects the system, TAP and models as a hub (`_host_board_eth_*()`,
  frame queues in `board.c`), so `/dev/eth` exists also without `--tap` and
  models are visible from the host with it. `sim-env/models/netdev.lua` is an
  IPv4 stack in Lua for device models (ARP, ICMP echo, UDP, TCP),
  `udp_sensor.lua` an example (UDP broadcast sensor). Program `nc`
  (`packages/dnx/apps/nc`) is a simple netcat (TCP/UDP client and server).
- Program `tar` (`packages/dnx/apps/tar`): ustar archives with pax headers for long
  names, gzip by zlib (`-z`; reading detects gzip). Compression uses a 4 KiB
  deflate window and memory level 4 (~30 KiB RAM, `COMPRESS_*` in `tar.c`),
  decompression needs ~45 KiB (32 KiB window). Regular files and directories
  only (no links, devices; mtime not restored: no `utime()` in libc).
  `-f -` is stdin/stdout (`tar -czf - /etc | nc ...`).
- File tools in `packages/dnx/apps`: `find` (tests `-name/-iname/-path/-type/-size/
  -mtime/-mmin/-newer/-empty`, actions `-print/-delete/-exec CMD {} ';'`,
  operators `! -a -o ( )`, `-maxdepth/-mindepth/-depth`; `-exec` starts the
  command by `process_create()` with arguments in single quotes),
  `sha256sum` (`-c`), `head`, `tail` (`-f` polls the file, finishes on CTRL+C
  or `process_terminate()`), `wc`, `mv` (`rename()`, between file systems
  copy and remove on `EXDEV`), `ps` (`process_stat_seek()`,
  user names by `auth`) and `kill` (TERM = `process_terminate()`, the program
  must check `process_is_terminate_requested()`; KILL = `process_kill()`).
  Simulator tests `tools: *` (`tools/simtest.py`).
- Program `hexed` (`packages/dnx/apps/hexed`, libtui): hexadecimal editor in
  overwrite mode (file size never changes, so block/character devices can be
  edited). The file is not loaded: the visible part is read to a window buffer
  (aligned to 512 B), changed bytes are kept in a sorted list (offset, value)
  and only they are written on save; undo records are limited (`UNDO_MAX`),
  bigger fills are written directly after confirmation. `mc` opens it by
  Shift+F4 / Alt+H. Simulator tests `hexed: *`.
- System services in `packages/dnx/apps`: `syslogd` (datagrams of `syslog()`
  of libc, `syslog.h`, to UDS socket `_PATH_LOG` `/run/syslog.sock`; file
  `-O` (default `/var/log/messages`) rotated at `-s` KiB to FILE.0..N-1 `-b`,
  remote server `-R host[:port]` (UDP 514), kernel log `-K`), `logger`,
  `logread` (`-a` rotated files, `-n`, `-f`), `crond` (system table
  `/etc/crontab` with user field, tables of users `/var/spool/cron/<user>`,
  read again when changed, commands by `__LIBC_SYSTEM_PROG__` as the user in
  its home, output to syslog; time parser `crond/cronparse.h` shared with
  `crontab`, privileged program), `mdnsd` (mDNS HOST.local, DNS-SD services
  `-s 'Instance,_http._tcp,80,txt'`, resolver `-r name.local`; socket bound
  to port 5353, group joined by `IP_ADD_MEMBERSHIP`). The interface driver
  passes multicast frames after `IOCTL_ETHIF__SET_MULTICAST` (first joined
  group, `igmp_mac_filter` of `inet.c`). `/dev/null` is ZERO driver major 1
  (read: end of file).
- Socket options: `setsockopt()`/`getsockopt()` (POSIX, descriptor) and
  `socket_setopt()`/`socket_getopt()` (`SOCKET *`) of `dnx/net.h` (also
  `sys/socket.h`), levels and names with values of Linux: `SOL_SOCKET`
  (`SO_RCVTIMEO`/`SO_SNDTIMEO` struct timeval: 0 no limit, shorter than 1 ms
  no waiting; `SO_TYPE`, `SO_ERROR`, `SO_RCVBUF`, `SO_KEEPALIVE`),
  `IPPROTO_IP` (`IP_ADD_MEMBERSHIP`/`IP_DROP_MEMBERSHIP` with `struct ip_mreq`
  in dnx address format, max 4 groups of socket, left at close),
  `IPPROTO_TCP` (`TCP_NODELAY`, `TCP_KEEPIDLE`, `TCP_KEEPINTVL`/`TCP_KEEPCNT`
  with `__NETWORK_LWIP_TCP_KEEPALIVE__`). `socket_set_recv_timeout()` and
  `socket_set_send_timeout()` (milliseconds, 0: no waiting) are inline
  wrappers of the timeouts. Kernel: syscalls `NETSETOPT`/`NETGETOPT`,
  `_net_socket_setopt()`/`_net_socket_getopt()` of `netm.c` (timeouts and
  `SO_TYPE` for all families, other options by family: INET), not supported
  option: `ENOPROTOOPT`. Test: `sockopttest` of `sim-env/testappset`
  (`kernel: socket options`).
- Transfer and hardware tools in `packages/dnx/apps`: `sb`/`rb` (YMODEM batch,
  XMODEM `-x`, through the terminal of the program in tty raw mode or serial
  device `-d`; protocol part `sb/ymodem.h`; compatible with lrzsz `lsb`/`lrb`
  and minicom), `mqtt_pub`/`mqtt_sub` (libmqtt, options of mosquitto tools,
  common part `mqtt_pub/mqttcli.h`), `i2cdetect`/`i2cget`/`i2cset` (bus number:
  temporary device file in `/run` by `driver_init()`, root; or device file of
  the bus; `i2cdetect/i2cbus.h`), `spitool` (full duplex transfer of SPI
  device), `gpioget`/`gpioset` (pins PA5, port.pin; `gpioget/gpiopin.h`),
  `owscan` (1-Wire SEARCH ROM, thermometers `-t`), `memtest` (heap buffer or
  address `-a` with `-f`, bandwidth `-b`), `flashtool` (NORFLASH info, read,
  write with verify, erase, blank, CRC32, dump), `cansend`/`candump` (frames
  in can-utils format). Simulator tests: `board: hwtools`, `board: services`
  (syslog, cron, MQTT), `board: mdns` (mDNS client of the board:
  `net mdns <name> <type>`, multicast of `models/netdev.lua`), `tools: sb/rb`
  (YMODEM peer of `simtest.py` on UART:1).
- Drivers are configured by structures (`IOCTL_<DRV>__CONFIGURE`) or by
  configuration strings (`IOCTL_<DRV>__CONFIGURE_STR` = `IOCTL_DEVICE__CONFIGURE_STR`,
  "key=value,key=value", parsed by `sys_opt_*()`, enumerations by
  `sys_opt_get_enum()`); the same string is the configuration of
  `driver_init(<drv>, <major>, <minor>, <path>, <config>)` (applied before
  the node is created); from shell: `modprobe -i <drv> <major> <minor> [path]
  -c <config>` (new device) or `modprobe -c <path> <config>` (existing device).
  Keys of each driver are documented in the table of section "Configuration
  string" of `<drv>_ioctl.h` (checked by `kernel/tools/cfgstr_check.py`).
- Simulator tests which only run a program with the SUMMARY line are listed in
  `sim-env/simtest.toml` (new board model test: program in `sim-env/tests` +
  entry of the list), other tests are in `tools/simtest.py`.
- Models, boards and tests of a project are kept in `projects/<name>/sim-env`
  (`simtest.toml`), not in `sim-env`: `tools/simtest.py --no-dnx --suite
  projects/<name>/sim-env`; board scripts find models of the workspace by
  `DNX_SIM_PATH` (set by make and simtest.py).
- `make test-sim` (`tools/simtest.py`) runs driver configuration string tests
  (`devcfg`), board tests (`sim-env/tests/*.lua`: GPIO, I2C, I2CEE, DS2482, SPI,
  SPIEE, MCP23S17, UART (echo, NMEA GPS), Ethernet (netdev: ping, UDP, TCP), SDSPI, board panel protocol with LCD and touch, BT817 EVE), the block layer test
  (`blkdev`: host disk with emulated constraints), `fstest` (ramfs, hostfs,
  FAT/ext4 image, flatfs/eefs/ext2/ext3 partitions formatted in dnx, ext2 on
  the SD card model and on the constrained disk, read-only romfs images: plain,
  compressed, compressed and encrypted, identical files stored once,
  `mkfpkg.py -c -l`),
  partitions (`part.lua`: GPT nodes, `fdisk`), `mkext` (`mkext.lua`: areas of
  disk 6, ext2/3/4, e2fsck), SDMMC (`sdmmc.lua`: card on disk 7, configuration
  strings, reinitialization by `modprobe -c`, ext4 on the card), encrypted
  volumes (`crypt.lua`: CRYPT driver and `cryptsetup` on disk 8 with emulated
  constraints, fstest; LUKS1 volumes of Linux formatted and checked on the host
  by libcryptsetup and libcrypto through `tools/luks1.py`, skipped without
  them; the Docker image has the `cryptsetup` package), `/dev/crypto`
  (`cryptotest`: cryptodev API of CRYPTO driver, known answers), `fwcrypt`
  (`fwcrypt: *`: files of `tools/fwcrypt.py` verified and decrypted, damaged
  files and other keys rejected),
  `udstest`, `hexed` (`hexed: *`: keys sent to the editor), `tar` (`tar: *`: archives of dnx read by Python `tarfile`,
  GNU/pax/two-member gzip archives of `tarfile` extracted by dnx, pipe, unsafe
  paths), file tools (`tools: *`: find, sha256sum, head/tail/wc, tail -f,
  mv, ps/kill, sb/rb), shell pipeline (`dsh: pipeline`: EOF of pipe), libc streams
  (`stdiotest` of the test appset), descriptors (`desctest` of the test
  appset: object type, descriptor of other process, closed shared
  descriptor), drvset partition (`--drvset`: example
  driver, fstest on its file system `dsramfs`, incorrect image) and
  `inettest` (`--tap`) in the simulator and checks their
  `SUMMARY:` lines (ext2/ext3/ext4/FAT images are checked by e2fsck/fsck.fat);
  use it to verify kernel/appset changes on PC. A test name filter runs a
  subset, e.g. `make test-sim SIMTEST_OPTS=board`.
- `--board <script>` loads the board model: kernel
  `src/cpu/posix/host/board.c` (interface `board.h`) with unmodified Lua 5.5
  sources in `src/cpu/posix/host/lua` (`CSRC_HOST_LIB`: compiled for the
  host without warnings, do not edit them). Board scripts, device models and
  tests are in the workspace `sim-env`. Lua runs in its own host thread,
  system events are queued. `gpio/posix` reports output changes and
  reads pins driven by the board. `i2c/posix` (master only) forwards bus
  primitives (start, address, write, read, stop) as synchronous requests to
  the board thread (Lua device models `i2c.attach()`, `sim-env/models`);
  without the board buses are empty (address NACK -> ENXIO). Devices are
  created by `modprobe -i I2C <bus> <n> <path> -c <config string>`. I2C
  device addresses are 7-bit (as in datasheets, e.g. EEPROM `address=0x50`)
  in the driver configuration and in board models; 10-bit addresses use
  `addr_10bit`.
  `spi/posix` sends each transceive as one synchronous request (mode and bit
  order in flags); CS is a GPIO pin set by the generic SPI driver, the board
  thread handles queued GPIO events before a request, so models see CS
  changes in order (`spi.attach(bus, cs, dev)`). Device models: `sim-env/models`. Boards in
  `sim-env/boards`, tests run in dnx in `sim-env/tests`, API in
  `sim-env/README.md`.
- `--panel <socket>` (needs `--board`) creates a Unix socket of the board
  panel; `tools/simpanel.py` (Python standard library only) connects to it
  and serves the panel in a web browser (`make run-sim PANEL=1
  SIM_OPTS="--board ..."`, http://localhost:8080). Protocol: JSON lines
  (signal definitions and changes, LCD frames) from the simulator, `set
  <id> <value>` and `touch <x> <y> <0|1>` lines to the simulator. Board
  scripts define signals (`panel.output/input/value/control`,
  `panel.on_touch`), pages in `sim-env/panel/<page>/` (and of projects in
  `projects/<name>/sim-env/panel/<page>/`, `simpanel.py --dir`) define the look
  (`/panel.js`: `data-signal`, `data-input`, `<canvas data-lcd>`).
  `ltdc/posix` registers its framebuffer by `_host_lcd_attach()`; an LCD
  thread in `board.c` sends changed lines (base64) every 50 ms. Touch goes to
  the board script, usually to the FT5336 model (`sim-env/models/ft5336.lua`)
  read by the system through the `I2C` driver.
- `--drvset <file>` maps a drvset partition image (`make build-sim-drvset`,
  `tools/drvset` for `config/sim-kernel`, i386 stubs of `ksymstub.S`) at
  `__OS_DRVSET_FLASH_ADDRESS__` (0x50000000) and its RAM after it
  (`_host_drvset_map()`); the kernel stores the symbol table address in the
  first word of that RAM. Interrupts are not emulated (partitions with
  interrupt handlers are rejected). Modules are initialized by `modprobe -i`.
- Licenses: `LICENSE.spdx` of components (root file covers listed workspace
  directories only), texts in `LICENSES/`; build writes
  `build/<name>.spdx` and `<name>-licenses.txt.gz` from `*.files` (sources of
  linked objects of kernel and appsets, `kernel/tools/licenses.py`); new third
  party library or program needs own `LICENSE.spdx`; program `licenses`
  prints the gzip file (default `/etc/licenses.txt.gz`, not added to ROMFS
  by the build).
- Kernel version: `kernel/VERSION` (do not edit the version in sources),
  `make bump-minor` / `bump-patch` / `tag-release` in `kernel/` (see
  `kernel/AGENTS.md`); then commit the submodule pointer in the workspace.
- `siminit` connects `--disk 1..3` (raw `/dev/hostdiskN`) as `PART` disks
  `/dev/sda..sdc` with partition nodes from GPT/MBR (`/dev/sdXn`, named GPT
  partitions `/dev/sdX-<name>`) and mounts FAT/ext4 in `/mnt/sdXn` (disk
  without partition table: whole disk in `/mnt/sdX1`). Test disk `sdb` is GPT (`write_gpt()` of `simtest.py`),
  `sda` is MBR, disk 5 is empty (`part.lua`: `fdisk`), disk 6 is divided
  into areas for `mkext` (`MKEXT_AREAS` of `simtest.py`), disk 7 is the card
  of SDMMC 0 (`host_disk=7`), disk 8 is the encrypted volume of `crypt.lua`
  (host disks 0..9). A host disk can be opened by one driver instance
  (HOSTDISK or SDMMC).
- `mkext` writes ext2/3/4 layout itself (no lwext4): every group starts with
  its metadata, root, lost+found and journal in group 0; ext4 has extents and
  metadata_csum, groups 1.. not initialized (lazy init by driver); ext2/3
  write all bitmaps and inode tables.
- Appset is linked as a relocatable object (`ld -r`), only
  `_program_table_desc` stays global, so appset symbols do not conflict with
  kernel and host library symbols. libc calls kernel by `_dnx_syscall` when
  `__LIBC_DNX_RTOS_ADDRESS__` is 0 or `__LIBC_APPSET_LINKED__` is defined
  (appset modes 1 and 2: also on microcontrollers; `ld -r` keeps `.text*`,
  `.rodata*`, `.data*`, `.bss*` sections separate (`--unique`, otherwise merged
  sections, e.g. string literals or objects without `-fdata-sections`, keep
  unused code; not `.eh_frame`, which must stay recognized by ld) and allocates common symbols
  (`-d`), the main appset also exports `_libc_vformat` and `_libc_vsscanf`).
- More appsets in the simulator: `make build-sim SIM_APPSETS="<appset>[:<config>] ..."`
  (default config `config/sim-appset` of the project, build `build/<project>/sim-<appset name>`). Other
  appsets get the table symbol `_program_table_desc_<appset name>`
  (`TABLE_SYMBOL` of `tools/appset`); when `__PROJ_APPSET_TABLE_ADDRESS__` is 0
  the generated `program_registration.c` puts a reference of the table (table,
  size, appset name) in the `dnx_appset_tables` section, `siminit` creates a
  `MEMBLOCK` device of each table (`/dev/appset<n>`) and mounts it by
  `appsetfs` in `/opt/<appset name>` (the main appset in `/bin`), as appset
  partitions are mounted on the microcontroller. Programs started by name are
  searched in the main appset, then in `__OS_PROGRAM_PATH__` of
  `config/sim-kernel` (`/bin:/opt/testappset`). `make test-sim` adds the test
  appset `sim-env/testappset` (`appsettest`, tests `appsets: testappset` and
  `appsetfs: mount/umount`; `stdiotest`, test `libc: stdio`; `desctest`, test
  `kernel: descriptors`; they are skipped
  when the simulator was built without it).
- A program fault (SIGSEGV, ...) is reported as APP CRASH like a CPU exception
  on the microcontroller; the simulator keeps running.

## Configuration files (important)

Files under `config/**` (`config.h`, `*_flags.h`) are **hybrid files read by
both C preprocessor and make**. Rules:

- Each flag is named `__FLAG_NAME__` and is defined twice: as a C `#define`
  and as a make assignment inside a `#/* … #*/` block. Keep both in sync.
- Boolean flags use `_YES_` / `_NO_`.
- Comments starting with `#` contain configtool (Lua) metadata, e.g.
  `# uC.ARCH = this:GetFlagValue(...)`. Do not reformat or remove them.
- Prefer changing configuration through configtool (`make config-…`); when
  editing by hand, edit only flag values and preserve the file layout.
- Do not run `clang-format` on configuration files.
- Optional `config/<name>/project_config.h` (hybrid C/Make) is included by
  `config.h` of the configuration; tools (configtool, BSP import, config_sync)
  never change it: definitions shared by configurations of a project go there.
- Configuration of a project lives in `projects/<name>/config/`; `kernel/config/` is only the
  kernel's default and is not used by the workspace build.
- Program selection: `__PROGRAMS_EXCLUDE_LIST__` in
  `config/*-appset/programs/programs_flags.h`.
- Stack size of programs: `__PROGRAMS_STACK_LIST__` in the same file (`dsh=1K5`: main
  thread, `httpsrv=-50%`, `ftpd=+512` (bytes): all threads of the program, `*=-25%`: all
  programs without own entry, applied by the kernel,
  `get_stack_size()` in `process.c`), see `tools/appset/README.md`.

## Coding style

- Formatting is defined by `.clang-format` (WebKit base, **8-space indent**,
  110 columns, braces always inserted, `PointerAlignment: Right`, includes not
  sorted). Run `clang-format -i <file>` on C/C++ files you change; do not
  reformat files you did not otherwise touch, and never format third-party
  code (FreeRTOS, FatFs, lwext4, Lua, zlib, …).
- C18 for C, C++11 for C++ (no RTTI, no exceptions). Builds use `-Os`,
  `-Wall -Wextra` and many `-Werror=…` flags — code must compile warning-free.
- Follow the existing file template: header block (`File/Author/Brief` +
  license), then sections `Include files`, `Local symbolic constants/macros`,
  `Local types, enums definitions`, `Local function prototypes`,
  `Local object definitions`, `Exported object definitions`,
  `Function definitions`.
- Every function has a Doxygen comment framed with `//====…` lines
  (`@brief`, `@param[in]/[out]`, `@return`).
- Licenses: kernel files use GPL-2.0-only with the note about programs and
  the drvset exception (`kernel/doc/license.txt`); configuration (`config/`,
  also kernel configuration), appset programs, libraries and newer files use
  MIT. Keep the license of the file you edit; ask before choosing a license
  for a new file if unclear.
- Code, comments and commit messages are in English. Commit messages are short
  sentences ending with a period, e.g. `Fix in the VFS.`, `Improvements in df.`\
- Formatting of Lua scripts is defined by `.stylua.toml` (4-space indent,
  120 columns). Run `stylua -s <file>` on Lua files you change (`-s` searches
  the configuration in parent directories when StyLua is not started in the
  workspace root); do not reformat files you did not otherwise touch.

## Kernel-side conventions (`kernel/src`)

- Drivers implement the `API_MOD_*` interface from `drivers/driver.h`
  (`API_MOD_INIT/RELEASE/OPEN/CLOSE/WRITE/READ/IOCTL/FLUSH/STAT`); file
  systems implement `API_FS_*` from `fs/fs.h`.
- Functions return an errno value (`ESUCC` on success), not -1/0.
- Use kernel services `sys_*` (`sys_malloc/sys_zalloc/sys_free`,
  `sys_mutex_*`, `sys_semaphore_*`, `sys_queue_*`, `sys_sleep_ms`,
  `sys_critical_section_*`, …) — never the user-space libc or raw FreeRTOS
  calls from drivers/fs. Mark unused args with `UNUSED_ARG1/2/…`.
- ioctl requests are defined in `<driver>_ioctl.h` with `_IO/_IOR/_IOW/_IOWR`
  as `IOCTL_<DRV>__<NAME>`.
- Drivers and file systems are discovered from directory structure by
  `drivers/adddriver.sh` and `fs/addfs.sh`; each module needs its `Makefile`
  with `__ENABLE_<NAME>__` guards and matching config flags in
  `config/arch/...` or `config/filesystems/...`. Use existing modules (e.g.
  `drivers/zero`, `fs/ramfs`) as templates.

## libc size flags

Flags of `config/<appset>/libc/libc_flags.h` reduce flash usage of libc
(default: everything enabled; missing flag in older configuration means
enabled): `__LIBC_ERRNO_STRING_LEN__` (`strerror()`/`perror()`: 0 empty,
1 number, 2 errno name, 3 description), `__LIBC_PRINTF_FLOAT__` (0 none,
1 `%f %e %g`, 2 also `%a`; disabled conversion prints `?`, Lua needs it),
`__LIBC_PRINTF_WIDE__` (`%lc`, `%ls`), `__LIBC_SCANF_FLOAT__` (disabled:
scanning stops), `__LIBC_STREAM_BUFFERING__` (off: all streams unbuffered).
Only functions linked by programs cost flash (`--gc-sections`), so the flags
are for features inside commonly linked functions.

## Users and file permissions

Kernel flag `__OS_ENABLE_PERMISSIONS__` (see `kernel/AGENTS.md`) and libc flag
`__LIBC_PERMISSIONS_ENABLE__` (off: `getuid()`/`getgid()` return 0,
`setuid()`, `setgid()`, `thread_setuid()`, `thread_setgid()`,
`process_create_as()` fail with `ENOSYS`, `umask()` returns 0) enable users:
`uid`/`gid` of threads (`setuid()`/`setgid()` change all threads of the
process as POSIX, `thread_setuid()`/`thread_setgid()` of `dnx/thread.h`
only the calling thread), per-process umask (022),
owner and mode checks of files, root-only syscalls (mount, chown, modprobe,
network configuration, reboot, …) and kill of own processes only. Programs:
`su [-c cmd] [user]` (privileged program: users give password of the
account, service `shell`; root without password), `sudo [-u user] <command>` (privileged program
declared by `PROGRAM_PARAMS_FLAGS(sudo, …, PROGRAM_FLAG_PRIVILEGED)`: runs as
root, asks for password of the calling user, user needs password line with
service `sudo`, e.g. `passwd -s shell,sudo bob`; waits for the command and
returns its status), `id`, `whoami`, `chown <user|uid>[:<gid>]
<files>`, `chmod <octal mode>`, `ls` (uid, gid columns), `top` (UID column),
`passwd` (privileged program: root manages accounts, `-u <uid> -G <gid>
-H <home> -S <shell>` change account of existing user without password;
users change own existing passwords after the current password is checked).
Process statistics (`process_stat_t`, Lua
`dnx.proc.stat()`) contain effective `uid`/`gid` of the main thread.
`getuid()`/`getgid()` return real IDs (user that started the process),
`geteuid()`/`getegid()` effective IDs: check privileges by `geteuid()`.
`login [-l] [prog]` (started by root, e.g. initd) and `telnetd` start the
shell of the account (default: prog, dsh / program of telnetd) in its home
directory by `process_create_as()`; `login` waits for the end of the session
(the terminal is not shared with the parent) and ends, with `-l` it shows the
login prompt again (terminal of initd). `su [-] [-c cmd] [user]` starts the
shell of the account (`-`: in its home directory), `cd` of `dsh` without
argument (or `~`) changes to the home directory, `ftpd` calls `thread_setgid()`/`thread_setuid()` in the
session thread (fallback without permissions: `ENOSYS`). `initd`/`siminit`
make `/tmp`, `/run` 0777 and `/dev/null`, `/dev/zero` 0666,
`/dev/urandom` 0444 (other devices: root only). The `passwd` file is created
with mode 0644 (user names for all: `dsh` prompt `user@host:path`, `id`,
`whoami`), the `shadow` file with mode 0600. Paths: libc flags
`__LIBC_PASSWD_FILE__`, `__LIBC_SHADOW_FILE__` (default accounts, ROMFS),
`__LIBC_PASSWD_RW_FILE__`, `__LIBC_SHADOW_RW_FILE__` (changes; the writable
files are used when the writable passwd file exists); keep writable files on
a file system with modes (not FAT). `tools/mkpasswd.py` creates lines of both
files. With
`__LIBC_PERMISSIONS_ENABLE__` `dsh` needs the `auth` library in the appset.
Test: `sim-env/tests/perm.lua`.
Programs must not depend on the kernel flag; use the libc flag or the
`ENOSYS` result.

## Appset-side conventions (programs and libraries)

- A program shared by appsets is a directory `packages/<source>/apps/<name>/`
  (dnx programs: `packages/dnx/apps`) with a `Makefile.in` listing sources:
  ```make
  CSRC_PROGRAMS   += $(PROG_ROOT_<NAME>)<name>/<name>.c
  CXXSRC_PROGRAMS +=
  HDRLOC_PROGRAMS +=
  ```
  and `pkg.lua` (`description`, `category` = array of names, also for one: `{ "shell" }`,
  `depends` = needed libraries,
  keep it up to date when includes of libraries change). An appset contains it
  by `programs/<name>.mk` (add it to each appset that should have the program,
  e.g. by `tools/appset/appsetedit.lua --add-prog <name> -d <appset>`):
  ```make
  PROG_ROOT_<NAME> = $(PACKAGES)/dnx/apps/
  include $(PACKAGES)/dnx/apps/<name>/Makefile.in
  ```
  A program specific to one appset is a directory `programs/<name>/` with
  the same `Makefile.in` (`PROG_ROOT_<NAME>` is set to `<appset>/programs/` by
  the generated Makefile). `addapps.sh` registers
  all programs found in `programs/` except `__PROGRAMS_EXCLUDE_LIST__`.
  Sources are compiled with absolute paths, `__FILE__` is relative to the
  workspace (`-ffile-prefix-map`).
- Declare the program with `PROGRAM_PARAMS(<name>, STACK_SIZE_…);` and an
  ordinary `int main(int argc, char *argv[])`. The program name (command) is
  the `.mk`/directory name and may contain `.` and `-` (`mkfs.eefs`); the
  `PROGRAM_PARAMS` identifier is the name with other characters than letters,
  digits and `_` replaced by `_` (`mkfs_eefs`, `addapps.sh`).
  `PROGRAM_PARAMS_EXTENDED(<name>, stack, preferred RAM)` and
  `PROGRAM_PARAMS_FLAGS(<name>, stack, preferred RAM, flags)` (flag
  `PROGRAM_FLAG_PRIVILEGED`: program runs as root, only for programs that
  check the caller themselves, like `sudo`) are extended forms. Stack sizes
  (`PROGRAM_PARAMS()`, `thread_attr_t::stack_size`, `STACK_SIZE_256` ...
  `STACK_SIZE_32K`, `STACK_SIZE_CUSTOM(bytes)`) are in bytes and cover only the
  code of the thread: the kernel adds space for context and syscalls;
  `process_stat()`/`thread_stat()` report whole stacks in bytes. After a
  change of program macros or the program table rebuild appsets from clean
  build directories.
- **No global or static variables in programs and libraries.** Each program
  may run in many instances, so all state goes into
  `GLOBAL_VARIABLES_SECTION { … };` (accessed through `global->…`) or into
  dynamically allocated memory. The build enforces this with
  `tools/appset/find_global_vars.sh` (any `.bss`/`.data` symbol fails the build).
  `const` data in flash is fine.
- Programs use the dnx libc from `packages/dnx/libs/libc` (POSIX-like API,
  `<dnx/os.h>`, `<dnx/misc.h>`, `<dnx/thread.h>`). Mind the small stack and
  heap — avoid large local arrays; prefer `malloc` or `global->` buffers.
  Big I/O buffers of block device or file transfers should be allocated by
  `posix_memalign()` with alignment `sysconf(_SC_LEVEL1_DCACHE_LINESIZE)`
  (at least `sizeof(void *)`), so DMA transfers on CPUs with data cache
  (STM32F7/H7) do not need kernel bounce buffers (see `dd`, `cp`).
- libc streams (`packages/dnx/libs/libc/source/stream.c`): regular files are fully
  buffered (`BUFSIZ`, buffer allocated at the first read/write), other files
  (terminals, pipes, devices) and `stderr` are unbuffered, so programs that
  read keys from the terminal, share a descriptor with a child process or mix
  `printf()` with `write()` on a terminal work as without buffering.
- Temporary files: `tmpfile()`, `mkstemp()` (`stdlib.h`) and `tmpnam(buf)`
  create unique names (`O_CREAT | O_EXCL`) in `P_tmpdir` (libc flag
  `__LIBC_TMP_DIR__`, default `/tmp`); `tmpfile()` removes the name just after
  creation (ramfs keeps data of removed open file until the last close, as
  POSIX `unlink()`), other file systems remove it at `fclose()`.
  `setvbuf()`/`setbuf()` (all modes, own buffer), `ungetc()` (one character),
  `fflush(NULL)` and `flockfile()`/`getc_unlocked()`/`putc_unlocked()` are
  supported; `FILE` has a recursive lock. Output streams are flushed by
  `exit()`, at return from `main()` (kernel calls `at_exit` of the process
  attributes, set by libc) and by `process_create()`/`system()` before the
  child is started; a killed process loses its buffered data. When a program
  writes a regular file with `write()` on `fileno(f)` too, call `fflush(f)`
  before. On an unbuffered stream a short read sets the EOF indicator and
  `getc()` does not check it before reading (keyboard polling, CTRL+C).
  `struct _libc_file` and `_libc_app_ctx_t` are shared between the libc of
  the parent and of the child process (stdin/stdout/stderr are created by
  the parent's libc), so all appsets must be built with the same libc.
  Speed: `perf -b stdio [-f dir]` (buffered and unbuffered streams);
  tests: `stdiotest` in `sim-env/testappset`.
- Atomic test and set of libc (futex, heap lock: `libc/source/atomic.h`):
  C11 `atomic_flag` (ldrex/strex) on CPUs with `__ARM_FEATURE_LDREX`, kernel
  `SYSCALL_ATOMICTAS` on Cortex-M0+ (compiler generates not atomic code). A
  multicore port whose ldrex/strex do not work between cores sets
  `-D__DNX_ATOMIC_KERNEL__` in `CPUCONFIG_CFLAGS` of both the kernel config
  (`cpu_flags.h`) and the appset projects (`project_flags.h`); libc checks
  the kernel at heap creation (mismatch: `malloc()` fails, `ENOTSUP`).
- A thread created with `detached = false` (or `attr == NULL`) must be joined
  by `thread_join()`/`thread_join2()`, also after `thread_cancel()`: its thread
  ID and slot stay reserved until join. Use `detached = true` for threads that
  are never joined. A killed process (`process_kill()`) that is not detached
  must be waited for by `process_wait()`, like a process that finished itself;
  its exit status is `PROCESS_STATUS_KILLED` (137).
- A shared library lives in `packages/<source>/libs/<lib>/` with a `Makefile.in`
  (`CSRC_LIB`, `CXXSRC_LIB`, `HDRLOC_LIB`) and `pkg.lua`, and is linked into an
  appset by `libs/<lib>.mk` (`LIB_ROOT_<NAME> = $(PACKAGES)/dnx/libs/`,
  `include $(PACKAGES)/dnx/libs/<lib>/Makefile.in`). Changes of libraries affect
  all appsets that contain them.
- `packages/dnx/libs/fwcrypt` verifies and decrypts firmware files of
  `tools/fwcrypt.py` (format in `fwcrypt.h`: 64-byte header, AES-256-CTR
  payload, Ed25519 signature of SHA-256 of header and cipher text). SHA-256
  and AES use `/dev/crypto` (CRYPTO driver, hardware when present), Ed25519
  verification is software (`ed25519.c`, from TweetNaCl, heap work area,
  ~2 KiB stack). `fwcrypt_decrypt()` verifies the whole file before the first
  output and hashes it again while decrypting; output may be used only when
  it returns 0. Program `fwcrypt` (info/verify/decrypt, raw 32-byte key
  files); simtest `fwcrypt: *`. Documentation: `guide/fwcrypt.md`.
- WireGuard: `netmgr` creates the interface by `ifadd(<name>, NET_FAMILY__INET,
  "wireguard")` and configures it by `ifup()` with `NET_INET_wg_config_t`
  (sections `[interface:<name>]` with `type = wireguard`, `[IP:<name>]`,
  `[peer:<name>:<peer>]`), program `wg` creates keys and shows status
  (`NET_INET_wg_status_t`). Simtest `wireguard` (`--tap`) uses the Python
  client `tools/wgpeer.py`. Documentation: `guide/wireguard.md`.
- `netmgr --conf-reload` does not interrupt networks with unchanged
  configuration (hash of sections).
- Full-screen terminal programs (`nano`, `mc`, `dialog`, `tuidemo`) use
  `packages/dnx/libs/libtui` (`tui.h`): tty raw mode (`IOCTL_TTY__RAW_MODE_ON/OFF`),
  screen buffers with differential refresh (slow serial links), key decoder
  (xterm/VT100/minicom sequences, Esc+digit as F key), modal boxes
  (`tui_msgbox`, `tui_question`, `tui_inputbox`, …) and `tui_suspend`/
  `tui_resume` for starting other programs, `tui_scroll` (full-width scroll
  hint: terminal scrolls rows instead of sending them). Blank areas are
  sent as screen clear / erase to end of line with background color (BCE
  terminals; `tui_set_bce(tui, false)` limits it to default background).
  `keytest` shows raw key codes.
  `mc` packs marked or current entries to `.tar.gz` (F2) by the `tar` program;
  the key label is shown only when `tar` is found (`/bin`, `confstr(_CS_PATH)`).
  Alt+I shows information about the file or directory (content counted).
  libtui and its programs can be built and tested on Linux with
  `-DTUI_PORT_POSIX` (termios port); dnx program macros need a small shim.
- The kernel splits a command line into arguments with shell quoting rules
  (single/double quotes, backslash; quoted parts are joined). `system()` passes
  the command to `__LIBC_SYSTEM_PROG__` (`dsh -e`) as one single-quoted
  argument.
- Lua (third-party, keep changes minimal): `packages/dnx/libs/lua/ldnxlib.c` adds
  `io.popen()` (program started without shell; output/input through a
  temporary file in `/run`, so it is not streamed). configtool runs on the
  target with `lua configtool-cli.lua <config.h>` and the `dialog` program.
- `packages/dnx/libs/luadnx` (MIT) contains Lua bindings to dnx services, preloaded
  by the `lua` program with `luadnx_openlibs()`: `lfs` (LuaFileSystem 1.8
  compatible), `dnx.sys` (system info, memory, CPU load, syslog, reboot,
  sleep), `dnx.proc` (spawn/run/wait/kill, process and thread statistics) and
  `dnx.spi` (`transceive(path, frame, ...)`: full duplex SPI transfer by
  `IOCTL_SPI__TRANSCEIVE`, all frames in one CS activation; `ENOTSUP` when
  the kernel is built without the SPI driver). Functions return
  `nil, message, errno` on error. Do not duplicate Lua standard library
  functionality there. Test script:
  `packages/dnx/libs/luadnx/test/luadnx_test.lua` (run on target).

## Working rules for agents

- Keep changes minimal and focused; do not refactor or reformat unrelated code.
- Never modify `build/`, generated files, or third-party sources unless the
  task explicitly requires it (third-party forks such as FatFs or lwext4 carry
  local patches — read before editing).
- Changes in `kernel/` belong to the submodule — point that out to the user and
  do not update the submodule pointer in the workspace unless asked.
- Do not change memory layout (`custom_linker_script.*`, partition addresses
  in `project_flags.h`) without being asked — wrong values brick the flash
  layout (partitions must be sector-aligned).
- After changes, build the affected partition (`make build-app-appset`,
  `make build-app-kernel`, …) if the toolchain is available, and report the
  result. If you cannot build, state it explicitly.
