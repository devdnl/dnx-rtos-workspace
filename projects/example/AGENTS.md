# AGENTS.md — project example

Rules of this project only. They supplement the main `AGENTS.md` of the workspace
and take precedence over it. For a new project copy this file to
`projects/<name>/` and replace its content; do not repeat the rules of the
workspace here.

## What this project is

Reference project of the workspace: application, bootloader and POSIX simulator.
New projects copy its files, so keep it generic: nothing specific to one product.

## Hardware and partitions

- Default configuration: STM32H7 (`config/*/project/project_flags.h`), other
  boards in `bsp/`.
- Appsets: `appset/app`, `appset/btl` (bootloader), `appset/mini` (test of appset
  mode 2); romfs: `romfs/app`.

## Build and test

```sh
make build-example-app      # application
make build-example-btl      # bootloader
make test-example-sim       # tests in the simulator
```

## Rules

- After a change of configuration flags keep the files in `bsp/` synchronized
  (`tools/config_sync.sh`).
