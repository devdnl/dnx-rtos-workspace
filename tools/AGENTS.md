# AGENTS.md — build system and tools

Details of the build system (`tools/workspace.mk`, target files of projects,
`tools/appset`, `tools/drvset`). Build commands and rules of the whole workspace
are in the main `AGENTS.md`. Paths are relative to the workspace.

## Project files and the core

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

## Notes

- Kernel build exports generated ioctl headers to `build/<project>/ioctl/`
  (libc includes `__LIBC_IOCTL_REQUEST_FILE__` `"../ioctl/ioctl_requests.h"`,
  relative to the appset build directory `build/<project>/<name>`).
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
- `make test-drvset` (`tools/drvset/test/test.sh`) builds the test kernel
  (`config/app-kernel` of the project + drvset and IRQ), drvset partitions (example, test
  drivers, negative tests) and checks them by `tools/drvset/drvset_check.py`
  (no hardware); output in `build/drvset-test`.
