# AGENTS.md — dnx RTOS workspace

Guidance for AI coding agents working in this repository. Read it before
changing code, configuration or build scripts.

## Other AGENTS.md files

This file describes the whole workspace. Details of its parts are in the files
below: before working on a part, read its file (also when your tool does not load
files of subdirectories automatically). A file of a subdirectory supplements this
file and takes precedence over it in its directory.

| File                         | Read before work on                                      |
|------------------------------|----------------------------------------------------------|
| `projects/<name>/AGENTS.md`  | the project `<name>` (if the file exists)                |
| `utils/AGENTS.md`            | **anything in a repository of a user project** (`utils/workspace_sync.toml` exists): files of the workspace are read only there |
| `packages/dnx/AGENTS.md`     | programs and libraries of dnx RTOS, libc, users          |
| `sim-env/AGENTS.md`          | POSIX simulator, board and device models, simulator tests |
| `tools/AGENTS.md`            | build system, `target_*.mk`, appset modes, drvset        |
| `kernel/AGENTS.md`           | kernel, drivers, file systems, network                   |

In a repository of a project based on the workspace the files of the workspace are
copied by `tools/workspace_sync.py`: do not add rules of the project to them, they
would be overwritten. Every project can have its own `projects/<name>/AGENTS.md`
(template: `projects/example/AGENTS.md`). `utils/AGENTS.md` tells agents that they
work in a project, which files of the workspace must not be changed, and describes
scripts and tools of the project (template to copy: `utils/AGENTS.md` of the
workspace, not used in the workspace itself). Both files belong to the project and
are not changed by the synchronization.

## What this repository is

`dnx-rtos-workspace` is a reference/multi-project workspace for **dnx RTOS** —
a Unix-like OS layer on top of FreeRTOS for 32-bit microcontrollers (STM32
F1/F3/F4/F7/H7, RP2040 `rp20xx`, RP2350 `rp23xx`). The workspace holds several projects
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
  `dist/`, `bsp/`, `AGENTS.md` (optional). Projects of the workspace: `example` (reference: app,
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
  e.g. `/shadow` of the image mounted in `/etc`; files not added to the image:
  `__ROMFS_EXCLUDE_LIST__`, e.g. `init-* !init-rp2040 sim` (only units of one
  board, the last matching pattern decides), set in BSP files; `__ROMFS_SIZE__`: partition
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
- `utils/` — scripts and tools of the user project, `AGENTS.md` (template for
  repositories of projects).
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
container without them gets a warning (remove it to create it again). Ports
published on Windows/macOS: defaults of the script, `utils/run_container.toml` of
the project (example `tools/run_container.toml`) and options `-p` before the
command; do not add ports of a project to the script. The image
needs network access to Docker Hub,
developer.arm.com and sourceforge.net.

If the toolchain is not available in your environment, do not try to install a
different GCC version or "fix" the Makefiles to work around it — say that the
build could not be verified.

## Build commands (top-level `Makefile`)

The project is selected by `PROJECT` (default `example`), its targets are defined in
`projects/<name>/project.mk` and `target_*.mk`, the common core is
`tools/workspace.mk` (details: `tools/AGENTS.md`).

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
- Appset build (`make -C tools/appset all APPSET_DIR=<appset>
  CONFIG_DIR=projects/<project>/config/<name> BUILD_DIR=build/<project>/<name>`,
  relative paths are relative to the workspace) runs `addapps.sh`, which
  generates `program_registration.c`, the program Makefile and the linker script
  in `build/<project>/<name>/program/`. Do not
  hand-edit generated files. Do not add Makefiles, configuration or scripts to
  appset directories: everything common belongs to `tools/appset`.
- `install*` and `config-*` targets need hardware / an interactive terminal —
  do not run them unless the user asks.
- Static analysis: `make check` inside `kernel/`, `make -C tools/appset check`
  / `checkprog` with `APPSET_DIR=projects/example/appset/app CONFIG_DIR=projects/example/config/app-appset`
  (cppcheck).
- `kernel/tools/tests.sh` builds the kernel for all test configurations in
  `kernel/tools/test_bsp/` and restores the kernel's default `config/`.
- Simulator: `make build-sim`, `make run-sim`; `make test-sim` runs the tests on PC,
  use it to verify kernel and appset changes, e.g. `make test-sim
  SIMTEST_OPTS=board` for a subset (details: `sim-env/AGENTS.md`).
- `make test-drvset` tests the drvset build without hardware.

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
  the drvset exception (`kernel/LICENSES/LicenseRef-dnx-RTOS.txt`); configuration (`config/`,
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
- Drivers are configured by structures (`IOCTL_<DRV>__CONFIGURE`) or by
  configuration strings (`IOCTL_<DRV>__CONFIGURE_STR` = `IOCTL_DEVICE__CONFIGURE_STR`,
  "key=value,key=value", parsed by `sys_opt_*()`, enumerations by
  `sys_opt_get_enum()`); the same string is the configuration of
  `driver_init(<drv>, <major>, <minor>, <path>, <config>)` (applied before
  the node is created); from shell: `modprobe -i <drv> <major> <minor> [path]
  -c <config>` (new device) or `modprobe -c <path> <config>` (existing device).
  Keys of each driver are documented in the table of section "Configuration
  string" of `<drv>_ioctl.h` (checked by `kernel/tools/cfgstr_check.py`).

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
- The kernel splits a command line into arguments with shell quoting rules
  (single/double quotes, backslash; quoted parts are joined). `system()` passes
  the command to `__LIBC_SYSTEM_PROG__` (`dsh -e`) as one single-quoted
  argument.
- libc details, users and permissions (`getuid()`, `sudo`, `passwd`), notes on
  particular programs and libraries: `packages/dnx/AGENTS.md`.

## Licenses and versions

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
- Keep these files up to date: a new rule or detail goes to the `AGENTS.md` of the
  part it describes, this file holds only what applies to the whole workspace.
