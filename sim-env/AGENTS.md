# AGENTS.md — POSIX simulator

Details of the POSIX simulator (`make build-sim`, `run-sim`, `test-sim`), its board
and device models and tests. Rules of the whole workspace are in the main
`AGENTS.md`. API of models and boards: `README.md` of this directory. Paths are
relative to the workspace.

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
  On Windows/macOS (no host network) `run_container.py` publishes port 2345 (other ports:
  `-p` or `utils/run_container.toml` of the project).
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
- `siminit` connects `--disk 1..3` (raw `/dev/hostdiskN`) as `PART` disks
  `/dev/sda..sdc` with partition nodes from GPT/MBR (`/dev/sdXn`, named GPT
  partitions `/dev/sdX-<name>`) and mounts FAT/ext4 in `/mnt/sdXn` (disk
  without partition table: whole disk in `/mnt/sdX1`). Test disk `sdb` is GPT (`write_gpt()` of `simtest.py`),
  `sda` is MBR, disk 5 is empty (`part.lua`: `fdisk`), disk 6 is divided
  into areas for `mkext` (`MKEXT_AREAS` of `simtest.py`), disk 7 is the card
  of SDMMC 0 (`host_disk=7`), disk 8 is the encrypted volume of `crypt.lua`
  (host disks 0..9). A host disk can be opened by one driver instance
  (HOSTDISK or SDMMC).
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
