# AGENTS.md — project based on the dnx RTOS workspace

Copy this file to `utils/AGENTS.md` of the project. It is not changed by the
synchronization with the workspace.

**When it applies:** the file `utils/workspace_sync.toml` exists, i.e. you work in
a repository of a **project** based on `dnx-rtos-workspace`. The workspace itself
does not have that file: ignore this file there.

The rules below apply to the whole repository, not only to `utils/`, and take
precedence over the main `AGENTS.md` and `AGENTS.md` files of the directories
listed below (they were written for work on the workspace itself).

## Files of the workspace: read only

These files are copies. They are developed in another repository and overwritten
(or removed) by `make workspace-sync`, so a change made here is lost and hides
the problem from the author of the workspace. **Do not edit, add, move, delete or
reformat** anything in:

| Path                      | Content                                            |
|---------------------------|----------------------------------------------------|
| `kernel/`                 | kernel, drivers, file systems, network, configtool |
| `packages/dnx/`           | programs and libraries of dnx RTOS, libc           |
| `tools/`                  | build system, scripts, simulator tests             |
| `sim-env/`                | simulator: device models, boards, tests            |
| `guide/`, `LICENSES/`     | documentation, texts of licenses                   |
| `Makefile`, `run_container.py`, `AGENTS.md` | files of the main directory      |

The definition of the synchronization is decisive, read it before the first change:

- each `dst` (or `src` when `dst` is not given) of `[[sync]]` entries in
  `utils/workspace_sync.toml` is read only too, also inside `projects/<name>/`
  (e.g. an appset taken from the workspace, `projects/hil/`),
- exceptions: files matching `exclude` of the entry, files not matching its
  `include`, and files that do not exist in the workspace in entries with
  `mode = "update"`. They belong to the project,
- a symbolic link can lead to the workspace or to another repository. Do not
  change files behind it: the change would be made there directly.

The same applies to the directories of the workspace and of the kernel outside
the project (`path` in `[workspace]` and `[kernel]`).

## Files of the project: work here

- `projects/<name>/` of the project: appsets, romfs, configuration, BSP files,
  targets (`project.mk`, `target_*.mk`), its own `AGENTS.md`,
- `packages/<source>/` other than `dnx`: own programs and libraries,
- `utils/`: scripts, tools, `workspace_sync.toml`, `run_container.toml`,
- own files in directories of the workspace, only when they are listed in
  `exclude` (e.g. a board of the simulator in `sim-env/boards/`).

In `projects/<name>/config/` change only values of flags. The set of flags comes
from the kernel: do not add, remove or rename them (own definitions:
`config/<name>/project_config.h`).

## When the workspace has to be changed

Read, search and build the files of the workspace freely. If the task cannot be
done without changing them (a bug, a missing function or option):

1. Stop before the change, also when it is one line.
2. Look for a solution in the project: configuration flag, driver configuration
   string, target in `project.mk`, own program or library in
   `packages/<source>/`. Do not copy a file of the workspace to the project to
   avoid this rule without asking the user.
3. If there is none, tell the user which file has to be changed and why. If the
   user wants it, prepare the change as a patch file for the `dnx-rtos-workspace`
   or `dnx-rtos-kernel` repository, do not apply it in the project.

A task given in general terms ("fix the build", "make the test pass") is not a
permission to change files of the workspace. Only the user can give it, for the
named files, e.g. for a diagnostic change. Restore such files afterwards.

## Other rules

- Do not run `make workspace-sync` and `tools/config_sync.sh` unless the user asks.
  `make workspace-sync SYNC_OPTS=-n` only shows the differences.
- Do not commit, switch branches or reset in `kernel/`, do not change its
  submodule pointer.
- Run formatters (`clang-format`, `stylua`) only on files of the project.
- New rules for agents go to `projects/<name>/AGENTS.md` or to the section below,
  not to `AGENTS.md` files of the workspace.
- Before finishing check that no file of the workspace is changed (add other
  paths of `[[sync]]` entries):
  ```sh
  git status --short -- kernel packages/dnx tools sim-env guide LICENSES \
      Makefile run_container.py AGENTS.md
  ```

## Scripts and tools of this project

<!-- Fill in after copying: scripts in utils/, how to run them, what they change. -->
