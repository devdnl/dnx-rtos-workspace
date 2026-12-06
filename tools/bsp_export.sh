#!/usr/bin/env bash
# @file    bsp_export.sh
# @brief   Export configuration of the project (config/* of the project, see
#          tools/bsp_common.sh: projects/<name>/bsp/<board>.bsp is exported
#          from projects/<name>/config, other location: PROJECT_DIR) to BSP file. Each exported
#          configuration directory is optimized for its CPU architecture
#          (__CPU_ARCH__ of the directory): files of other architectures are
#          not exported (they have default values after import).
#
#          Usage: tools/bsp_export.sh <bsp-file> [dirs]
#            dirs   configuration directories (names of config/*): patterns
#                   separated by '|', pattern with '*' is a shell pattern,
#                   other patterns are prefixes, e.g. "all" or "*" (default),
#                   "app*|btl*", "app-|sim-", "sim-" (quote patterns with '*'
#                   or '|' in the shell)
#
#          MIT License, Copyright (C) 2026 Daniel Zorychta <daniel.zorychta@gmail.com>
#          (license text: tools/bsp_common.sh)

set -euo pipefail

source "$(dirname -- "${BASH_SOURCE[0]}")/bsp_common.sh"

if [ "$#" == "0" ]; then
    echo "Usage: $0 <bsp-file> [dirs]"
    exit 1
fi

bsp="$(bsp_abspath "$1")"
spec="${2:-*}"

proj="$(bsp_project_dir "$bsp")"

dirs=""
for dir in "$proj"/config/*/; do
    [ -d "$dir" ] || continue
    name="$(basename "$dir")"
    if bsp_match "$name" "$spec"; then
        dirs="$dirs,config/$name"
    fi
done

if [ -z "$dirs" ]; then
    echo "[error] no configuration directory matches '$spec'" >&2
    exit 1
fi

bash "$BSP_CONFIGTOOL" export="$bsp":"$proj/$dirs"
lua "$BSP_ROOT_DIR/tools/optimize_bsp.lua" "$bsp"
