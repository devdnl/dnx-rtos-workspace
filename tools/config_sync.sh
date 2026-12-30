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
#               (values of the projects are kept: exported before the sync and
#               imported again, new flags get default values)
#            4. every BSP file of the projects is imported to a temporary
#               directory (its configuration directories are reset to the
#               default configuration before import, configuration without
#               defaults, e.g. config/board and project_config.h, is taken from
#               the project) and exported again with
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


tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

#--- Steps 1-3: sync configurations of projects with defaults -----------------
# values of the configuration directory are exported to a temporary BSP file,
# the directory is replaced by the default configuration and the values are
# imported again (flags not existing in the default configuration are dropped,
# new flags get default values)
sync_defaults()
{
    local suffix="$1" src="$2" target proj name

    if [ ! -d "$src" ]; then
        echo "[error] source directory not found: $src" >&2
        exit 1
    fi

    for target in projects/*/config/*-"$suffix"; do
        if [ ! -d "$target" ]; then
            continue
        fi
        echo "==> Sync $target with default from $src"
        proj="$BSP_ROOT_DIR/$(dirname "$(dirname "$target")")"
        name="$(basename "$target")"
        rm -f "$tmp/values.bsp"
        bash "$BSP_CONFIGTOOL" export="$tmp/values.bsp":"$proj/,config/$name" > /dev/null
        bsp_copy_defaults "$src" "$target"
        bash "$BSP_CONFIGTOOL" import="$tmp/values.bsp":"$proj/" > /dev/null
    done
}

sync_defaults kernel kernel/config
sync_defaults appset tools/appset/config
sync_defaults romfs  tools/romfs/config

#--- Step 4: re-import and re-export every BSP file ---------------------------

failed=false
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

    # configuration without defaults is taken from the project; BSP file is not
    # changed if the project does not have it (it would be lost by the export)
    proj="$(dirname "$(dirname "$bsp")")"
    for name in $(bsp_dirs "$bsp"); do
        bsp_copy_own "$name" "$proj" "$tmp"
    done

    missing=""
    for file in $(bsp_own_files "$bsp"); do
        if [ ! -f "$tmp/$file" ]; then
            missing="$missing $file"
        fi
    done
    if [ -n "$missing" ]; then
        echo "[error] $bsp skipped, files not found in $proj:$missing" >&2
        failed=true
        continue
    fi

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

if $failed; then
    echo "[error] some BSP files were not synchronized (see above)" >&2
    exit 1
fi

echo "== Configuration synchronized."
