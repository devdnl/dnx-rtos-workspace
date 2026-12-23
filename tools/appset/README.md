# Appset build base

The directory contains everything that is common to all application sets
(appsets) of the workspace: the Makefile, the default appset configuration
and the build scripts. An appset directory (e.g. `projects/example/appset/app`,
`projects/example/appset/btl`) contains only its programs and libraries:
```
<appset>/
  programs/
    <name>.mk           program of packages/<source>/apps/<name>
    <name>/Makefile.in  local program of the appset
  libs/
    <name>.mk           library of packages/<source>/libs/<name>
    <name>/Makefile.in  local library of the appset
```

Packages (programs and libraries shared by appsets and projects) are placed in
`packages/<source>/apps/<name>` and `packages/<source>/libs/<name>`: the source
`dnx` contains packages of dnx RTOS, other sources are own packages of projects of
the workspace. Program of a package (the same for libraries, `LIB_ROOT_<NAME>` and
`libs/`, `$(PACKAGES)` is the directory `packages` of the workspace):
```make
# Makefile for GNU make

PROG_ROOT_CAT = $(PACKAGES)/dnx/apps/
include $(PACKAGES)/dnx/apps/cat/Makefile.in
```
Directories `apps` and `libs` of all sources are include paths of the appset
(`#include <zlib/zlib.h>`), sources sorted by name, `dnx` the last one.

Local program (`PROG_ROOT_<NAME>` is set by the build to `<appset>/programs/`,
the name is upper case, `-` and `.` are replaced by `_`):
```make
CSRC_PROGRAMS   += $(PROG_ROOT_INITD)initd/initd.c
CXXSRC_PROGRAMS +=
HDRLOC_PROGRAMS +=
```

All programs of the appset are built except programs listed in
`__PROGRAMS_EXCLUDE_LIST__` of the configuration
(`<config>/programs/programs_flags.h`).

Stack sizes are given in bytes (`STACK_SIZE_*` of `stdio.h`: `256`, `512`, `768`, `1K`,
`1K5`, `2K`, `3K`, `4K`, `6K`, `8K`, `12K`, `16K`, `32K`, `STACK_SIZE_CUSTOM(bytes)`): the
stack used by the code of the thread only. Space for the thread context
(constant of the CPU) and stack of the kernel (`__OS_IO_STACK_DEPTH__`) are added by the kernel. `top` shows sizes and usage of whole
stacks in bytes.

Stack size of programs is set by `__PROGRAMS_STACK_LIST__` of the same file, without
changes in `packages/`: `<program>=<value>` separated by spaces, one entry for a program,
e.g. `"dsh=1K5 lua=6000 httpsrv=-50% ftpd=+512"`:

| Value                                | Meaning                                                      |
|--------------------------------------|--------------------------------------------------------------|
| `1K`, `1K5`, `2K`, ...               | stack size of the main thread (`STACK_SIZE_<value>`)         |
| `6000`                               | stack size of the main thread in bytes                       |
| `-50%`, `+25%`                       | change of stack size of all threads (-99%..+1000%)           |
| `-256`, `+512`                       | change of stack size of all threads in bytes                 |

Entry `*` (relative value only, e.g. `*=-25%`) is used for all programs of the appset that have no
own entry: an entry of a program has priority and replaces it completely (`*=-25% dsh=1K5`: `dsh`
gets 1.5 KiB for the main thread without change of its threads, other programs -25%). Threads of the
kernel and drivers are not changed.

Relative values are applied by the kernel to the size requested in the program code
(`PROGRAM_PARAMS()`, `thread_create()`, also threads created by libraries). The result is at least
`__OS_TASK_MIN_STACK_DEPTH__` levels; space for context and kernel is added later and is not
changed. Programs outside the list keep their
defaults. A program that is not in the appset causes only a warning, an incorrect value stops the
build. Stack usage of programs is shown by `top`.

`__PROJ_APPSET_TABLE_SIZE__` is the partition size in bytes (`rom` region of
the linker script). `.ARM.exidx` is placed before `.data`, so the initial values
of `.data` end the image (`appsetfs` computes the used space from the table).

Program name (command) is the name of the `.mk` file (without `.mk`) or of the
program directory, it can contain `.` and `-` (`mkfs.eefs.mk`). The program
declares `PROGRAM_PARAMS(<identifier>, ...)`: the name with characters other
than letters, digits and `_` replaced by `_` (`PROGRAM_PARAMS(mkfs_eefs, ...)`).
`addapps.sh` stops the build when two programs have the same identifier
(`mkfs.eefs` and `mkfs_eefs`).

## Usage
The appset is built by the top-level targets of the workspace
(`make build-app-appset`, `make build-btl-appset`, `make build-sim-appset`),
which call:
```
make -C tools/appset all APPSET_DIR=<appset> [CONFIG_DIR=<config>] [BUILD_DIR=<build>] [BOARD_NAME=...] [PROJECT_OPTS=...]
```

| Variable | Description |
|----------|-------------|
| `APPSET_DIR` | appset directory (`programs/`, `libs/`), required to build |
| `CONFIG_DIR` | appset configuration, default: `tools/appset/config` |
| `BUILD_DIR` | build directory (objects, generated files, `output/appset.{elf,hex,bin,o}`), default: `build/<appset name>` |
| `APPSET_DEFS` | definitions added to `build/defs.h`: `NAME` (`#define NAME`) or `NAME=VALUE` (`#define NAME VALUE`, number or identifier), separated by spaces |
| `APPSET_MODE` | appset mode of the kernel (`__OS_APPSET_MODE__`, given by the workspace): `0` separate partition (default, `output/appset.{elf,hex,bin}`), `1` linked with kernel, `2` single application (exactly one program, checked): libc is compiled with `__LIBC_APPSET_LINKED__` (direct kernel call, references `__dnx_sc_<n>` of used syscalls), outputs `output/appset.o` (relocatable object linked with the kernel, `ld -r` with separate `.text*`, `.rodata*`, `.data*`, `.bss*` sections, only the program table and `_libc_vformat`/`_libc_vsscanf` of the main appset are global) and `output/appset.syscalls` (numbers of syscalls used by the appset, read from relocations after `--gc-sections`); objects are compiled again when the mode changes (`build/appset_mode`) |
| `TABLE_SYMBOL` | POSIX simulator: global symbol of the program table in `output/appset.o`, default: `_program_table_desc` (main appset), other appsets linked with the same kernel use unique names (`SIM_APPSETS` of the workspace), their table references are put in the section `dnx_appset_tables` (name, size), `siminit` mounts them by `appsetfs` |

Relative paths are relative to the workspace directory. The workspace build
uses `projects/<project>/config/<name>` and `build/<project>/<name>` (e.g.
`config/sim-appset` and `build/example/sim-appset` for the simulator appset
built from `projects/example/appset/app`), so appsets built from the same
directory with different configurations do not share objects. The ioctl
headers of the kernel are in `build/<project>/ioctl` (`__LIBC_IOCTL_REQUEST_FILE__`
is relative to the build directory of the appset: `../ioctl/ioctl_requests.h`).

The build generates `build/defs.h` in the build directory (included by
`#include <build/defs.h>`): `COMMIT_HASH`, `BRANCH_NAME`, `BOARD_NAME`,
`BOARD_NAME_<board>`, `PROJECT_<board>`, `PROJECT_OPTS` and definitions of `APPSET_DEFS`. The
workspace passes `APPSET_DEFS` of the project Makefile to all appsets, of the
board and of the simulator, so a program can test the project independently
of the target and `ARCH_posix` only where the simulator differs:
```
APPSET_DEFS = STEROWNIK HW_REV=2                 # project.mk of the project
build-btl-appset : APPSET_DEFS += BOOTLOADER     # definition of one appset
```
```c
#include <build/defs.h>

#if defined(STEROWNIK) and (HW_REV >= 2)
...
#endif
```
The file is updated only when its content changes, so programs including it
are rebuilt after a change of the definitions.

Targets:

| Target | Description |
|--------|-------------|
| `all` | build appset |
| `clean` | remove build directory |
| `config` | configuration (configtool), without `CONFIG_DIR`: default configuration |
| `check`, `checkprog`, `quickcheck` | static code analysis (cppcheck) |
| `rungens` | start generator scripts |
| `help` | list of targets |

## Appset editor
`appsetedit.lua` adds and removes packages (`packages/<source>/apps`,
`packages/<source>/libs`) in an appset: it creates and deletes the `<name>.mk`
files. Local programs and libraries of the appset (directories) are not changed.
The editor runs in the terminal (`dialog` program, Lua 5.3 or newer) by the
targets of the workspace, e.g.:
```
make edit-example-app-appset     # $(APP_APPSET_DIR) of the project
make edit-example-btl-appset     # $(BTL_APPSET_DIR)
make edit-example-sim-appset     # $(SIM_APPSET_DIR)
```
or directly (project targets of own appsets: `$(call edit_appset,<appset directory>)`):
```
lua tools/appset/appsetedit.lua projects/example/appset/app
```
Programs and libraries are selected by categories (menu `All` and the
categories of packages, number of selected packages in each one, a package
can be in more categories). The
checklists show description and needed libraries of each package. When a
selected program or library needs a library which is not in the appset, the
editor offers to add it; removal of a library needed by the appset is
confirmed. Changes are shown and written by `Save` (or on exit).

A package is named by its name, a name used in more sources by
`<source>/<name>` (e.g. `dnx/cat` and `machine/cat`); only one package of a
name can be in the appset (one `<name>.mk` file).

Command line (no TUI), e.g. in scripts:
```
appsetedit.lua -a [-C network]                       # packages of the workspace
appsetedit.lua -l [-C network] <appset>              # list of the appset
appsetedit.lua -c <appset>                           # check, exit code 1 on error
appsetedit.lua --add-prog httpsrv,nano -d <appset>   # add programs and needed libraries
appsetedit.lua --remove-prog nano --remove-lib libtui <appset>
appsetedit.lua --remove-prog cat --add-prog machine/cat <appset>
appsetedit.lua -n ...                                # dry run: show changes only
```
A library needed by other packages of the appset is removed only with
`--force`.

Appsets of the old format (`$(COMMON_APPS)`, `$(COMMON_LIBS)` of the directory
`common/` before packages) are converted by `appsetedit.lua -m <appset>` (the
TUI offers the conversion too), packages are taken from `packages/dnx`.

Description, category and dependencies of a package are in `pkg.lua` of its
directory (`packages/<source>/apps/<name>/pkg.lua`,
`packages/<source>/libs/<name>/pkg.lua`), the file returns a table (data only,
loaded in an empty environment):
```lua
return {
    description = "HTTP server with Lua script support",
    category = { "network", "security" },
    depends = { "bs", "conf_parser", "http-multipart-parser", "http-parser", "lua" },
}
```
- `description` - text in the checklist,
- `category` - array of categories of the package (default `other`), always
  written as an array, also for one category: `{ "shell" }` (the package is
  listed in each category, once in `All`; it is the
  same entry of the appset in all of them), categories of
  `packages/dnx`: programs `shell`, `system`, `storage`, `network`,
  `security`, `archive`, `tui`, `script`, `test`, `example`; libraries
  `system`, `security`, `data`, `archive`, `network`, `script`, `tui`,
- `depends` - libraries needed by the package, also by a library (`luadnx`
  needs `lua`): names of libraries of packages or local libraries of the
  appset, `<source>/<name>` for a library of the given source (a name used in
  more sources is resolved to the library of the source of the package),
- `essential = true` - library needed by every appset with programs (`libc`).

A new package should have `pkg.lua` (without it the package is listed with no
description, in category `other` and without dependencies).

## Files
- `Makefile` – build of the appset,
- `config/` – default appset configuration (template of `config/*-appset` of projects,
  used by `tools/config_sync.sh` and BSP import),
- `addapps.sh` – generates the program registration table
  (`program_registration.c`), the makefile of programs and libraries and the
  linker script (`<build>/program/`),
- `memory_layout.ld` – memory layout of the appset image,
- `find_global_vars.sh` – checks that programs and libraries do not contain
  global variables (each program can run in many instances),
- `rungens.sh` – starts generator scripts,
- `appsetedit.lua` – appset editor (packages of `packages/`).

Paths of sources are absolute, objects are placed in
`<build>/<arch>/obj/<path in workspace>`, file names (`__FILE__`, debug
information) are relative to the workspace directory.

## ROMFS
The ROMFS image is built by `tools/romfs` in the same way:
```
make -C tools/romfs all ROMFS_DIR=projects/example/romfs/app [CONFIG_DIR=projects/example/config/app-romfs] [BUILD_DIR=build/example/app-romfs]
```
`ROMFS_DIR` is the directory with files of the image, the default
configuration is `tools/romfs/config`.
