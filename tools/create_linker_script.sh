#!/usr/bin/env bash

# usage: create_linker_script.sh <custom_linker_script.h> <custom_linker_script.ld>
# (paths relative to the current directory or absolute)
in="$(realpath -m "$1")"
out="$(realpath -m "$2")"

cd "$(dirname "$0")"

echo "Creating custom linker script..."

(bash ../kernel/tools/configtool.sh tolua="$in") | (lua  ./create_linker_script.lua) > "$out"
