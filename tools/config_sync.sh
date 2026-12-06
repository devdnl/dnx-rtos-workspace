#!/usr/bin/env bash
# @file    config_sync.sh
#
# @brief   Synchronize configuration directories of all projects
#          (projects/*/config/*) and their BSP files (projects/*/bsp/*.bsp)
#          with the default configurations of the kernel, appset and romfs
#          build bases:
#
#            1. config/*-kernel  is synchronized with kernel/config
#            2. config/*-appset  is synchronized with tools/appset/config
#            3. config/*-romfs   is synchronized with tools/romfs/config
#               (values of the project are kept, new flags get default values)
#            4. every BSP file of the projects is imported to a temporary
#               directory (its configuration directories are reset to the
#               default configuration before import) and exported again with
#               the same configuration directories (each directory is
#               optimized for its CPU architecture); the configuration of the
#               projects is not changed
#            5. BSP files given as arguments are applied in the given order
#               (imported to the configuration of their projects), e.g. to
#               restore the configuration of a project from its BSP files
#
#          Usage: tools/config_sync.sh [BSP file...]
#
# @note    All paths are relative to the workspace root (the parent
#          directory of this script).
#
#          MIT License
#
#          Copyright (C) 2025 Daniel Zorychta <daniel.zorychta@gmail.com>
#
#          Permission is hereby granted, free of charge, to any person obtaining
#          a copy of this software and associated documentation files (the
#          "Software"), to deal in the Software without restriction, including
#          without limitation the rights to use, copy, modify, merge, publish,
#          distribute, sublicense, and/or sell copies of the Software, and to
#          permit persons to whom the Software is furnished to do so, subject to
#          the following conditions:
#
#          The above copyright notice and this permission notice shall be included
#          in all copies or substantial portions of the Software.
#
#          THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
#          OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
#          MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
#          IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
#          CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
#          TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
#          SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

set -euo pipefail

ROOT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

source tools/bsp_common.sh

for bsp in "$@"; do
    if [ ! -f "$bsp" ]; then
        echo "[error] BSP file not found: $bsp" >&2
        exit 1
    fi
done


#--- Steps 1-3: sync configurations of projects with defaults -----------------
sync_defaults()
{
    local suffix="$1" src="$2" target

    if [ ! -d "$src" ]; then
        echo "[error] source directory not found: $src" >&2
        exit 1
    fi

    for target in projects/*/config/*-"$suffix"; do
        if [ ! -d "$target" ]; then
            continue
        fi
        echo "==> Sync $target with default from $src"
        bsp_copy_defaults "$src" "$target"
    done
}

sync_defaults kernel kernel/config
sync_defaults appset tools/appset/config
sync_defaults romfs  tools/romfs/config

#--- Step 4: re-import and re-export every BSP file ---------------------------
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

for bsp in projects/*/bsp/*.bsp; do
    if [ ! -f "$bsp" ]; then
        continue
    fi

    # configuration directories included in the BSP file
    dirs=$(bsp_dirs "$bsp" | paste -sd'|')
    if [ -z "$dirs" ]; then
        echo "[warning] $bsp: no configuration directories" >&2
        continue
    fi

    rm -rf "$tmp/config"

    echo "==> Import $bsp"
    PROJECT_DIR="$tmp" bash tools/bsp_import.sh "$bsp"

    echo "==> Export $bsp ($dirs)"
    PROJECT_DIR="$tmp" bash tools/bsp_export.sh "$bsp" "$dirs"
done

#--- Step 5: apply BSP files given as arguments --------------------------------
for bsp in "$@"; do
    echo "==> Apply BSP $bsp"
    bash tools/bsp_import.sh "$bsp"
done

echo "== Configuration synchronized."
