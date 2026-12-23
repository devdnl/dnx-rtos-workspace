#!/usr/bin/env bash
#-------------------------------------------------------------------------------
#
# Script add programs and libraries to the system.
#
# Programs and libraries of the appset (<appset>/programs, <appset>/libs):
#   <name>.mk           program/library of packages/<source>/{apps,libs} (the file
#                       sets PROG_ROOT_<NAME>/LIB_ROOT_<NAME> and includes its
#                       Makefile.in)
#   <name>/Makefile.in  local program/library of the appset (PROG_ROOT_<NAME>/
#                       LIB_ROOT_<NAME> is set by the generated Makefile)
#
#-------------------------------------------------------------------------------

# configuration
script_dir="$(cd "$(dirname "$0")" && pwd)"
Makefile_name="Makefile"
program_registration_file_name="program_registration.c"
linker_script_file_name="layout.ld"
project_flags_file="$5/project/project_flags.h"
appset_rom_section_address=$(cat $project_flags_file | grep __PROJ_APPSET_TABLE_ADDRESS__ | sed  's/.*__PROJ_APPSET_TABLE_ADDRESS__\s*//')
appset_rom_section_size=$(cat $project_flags_file | grep __PROJ_APPSET_TABLE_SIZE__ | sed  's/.*__PROJ_APPSET_TABLE_SIZE__\s*//')
appset_ram_section_address=$(cat $project_flags_file | grep __PROJ_APPSET_RAM_ADDRESS__ | sed  's/.*__PROJ_APPSET_RAM_ADDRESS__\s*//')
appset_ram_section_size=$(cat $project_flags_file | grep __PROJ_APPSET_RAM_SIZE__ | sed  's/.*__PROJ_APPSET_RAM_SIZE__\s*//')

if [ "$appset_rom_section_address" = "" ]; then
    echo "Unable to get appset section address! Error in $project_flags_file: __PROJ_APPSET_TABLE_ADDRESS__"
    exit 1
fi

if [ "$appset_rom_section_size" = "" ]; then
    echo "Unable to get appset section size! Error in $project_flags_file: __PROJ_APPSET_TABLE_SIZE__"
    exit 1
fi

if [ "$appset_ram_section_address" = "" ]; then
    echo "Unable to get appset RAM address! Error in $project_flags_file: __PROJ_APPSET_RAM_ADDRESS__"
    exit 1
fi

if [ "$appset_ram_section_size" = "" ]; then
    echo "Unable to get appset RAM size! Error in $project_flags_file: __PROJ_APPSET_RAM_SIZE__"
    exit 1
fi

# variables
program_list=
declare -A stack_size    # program name -> stack size of the main thread [B] (C expression)
declare -A stack_percent # program name -> change of stack size of all threads [%]
declare -A stack_offset  # program name -> change of stack size of all threads [B]
declare -A stack_entry   # program name -> 1: program has own entry (entry "*" is not used)

#-------------------------------------------------------------------------------
# @brief  Check incoming arguments
# @param  arguments
# @return None
#-------------------------------------------------------------------------------
function check_args()
{
    local args="$1"

    if [ "$1" == "" ] || [ "$2" == "" ] || [ "$3" == "" ] || [ "$4" == "" ] || [ "$5" == "" ]; then
        echo "Usage: $args <appset_path> <output_path> <app-include> <app-exclude> <config-path>"
        exit 1
    fi
}

#-------------------------------------------------------------------------------
# @brief  Remove entries from input list by using exclude list.
# @return new list
#-------------------------------------------------------------------------------
filter_list() {
    local input="$1"
    local exclude="$2"
    local result=""

    for item in $input; do
        skip=0
        for remove in $exclude; do
            [[ "$(prog_name "$item")" == "$remove" ]] && skip=1 && break
        done
        [[ $skip -eq 0 ]] && result="$result $item"
    done

    echo "$result"
}

#-------------------------------------------------------------------------------
# @brief  Program name (command): name of program directory or .mk file without
#         the .mk extension, can contain '.' and '-' (e.g. mkfs.eefs)
# @param  path of program directory or .mk file
# @return program name
#-------------------------------------------------------------------------------
function prog_name()
{
    local name="${1##*/}"
    echo "${name%.mk}"
}

#-------------------------------------------------------------------------------
# @brief  C identifier of program used by PROGRAM_PARAMS() in the program
#         source: program name with characters other than letters, digits and
#         '_' replaced by '_' (mkfs.eefs -> mkfs_eefs)
# @param  path of program directory or .mk file
# @return program identifier
#-------------------------------------------------------------------------------
function prog_ident()
{
    local name="$(prog_name "$1")"
    echo "${name//[^A-Za-z0-9_]/_}"
}

#-------------------------------------------------------------------------------
# @brief  Check that program identifiers are unique (e.g. mkfs.eefs and
#         mkfs_eefs have the same identifier).
# @param  None
# @return None, exit on error
#-------------------------------------------------------------------------------
function check_program_identifiers()
{
    local dup=$(for prog in $program_list; do prog_ident "$prog"; done | sort | uniq -d)

    if [ -n "$dup" ]; then
        echo "addapps.sh: programs with the same identifier (PROGRAM_PARAMS): $dup" >&2
        exit 1
    fi
}

#-------------------------------------------------------------------------------
# @brief  Parse stack configuration of programs (__PROGRAMS_STACK_LIST__):
#         entries <program>=<value> separated by spaces, value:
#           1K, 1K5, 2K, ...  stack size of the main thread (STACK_SIZE_<value>)
#           <n>               stack size of the main thread [B]
#           +<n>%, -<n>%      change of stack size of all threads of the program [%]
#           +<n>, -<n>        change of stack size of all threads of the program [B]
#         Entry "*" (only +/-<n>% or +/-<n>) is used for all programs without own entry.
# @param  $1    list
# @return None, exit on error
#-------------------------------------------------------------------------------
function parse_stack_list()
{
    local entry name value prog known num

    # no pathname expansion of entries (entry "*")
    local - && set -f

    for entry in $1; do
        name="${entry%%=*}"
        value="${entry#*=}"

        if [ "$name" == "$entry" ] || [ -z "$name" ]; then
            stack_list_error "$entry" "expected <program>=<value>"
        fi

        if [ -n "${stack_entry[$name]:-}" ]; then
            stack_list_error "$entry" "program is already in the list"
        fi
        stack_entry[$name]=1

        num="${value//[!0-9]/}"
        if [ "${#num}" -gt 6 ]; then
            stack_list_error "$entry" "value out of range"
        fi
        num=$((10#${num:-0}))

        if [[ "$value" =~ ^(768|1K|1K5|2K|3K|4K|6K|8K|12K|16K|32K)$ ]]; then
            stack_size[$name]="STACK_SIZE_$value"
        elif [[ "$value" =~ ^[0-9]+$ ]]; then
            if [ "$num" -lt 1 ] || [ "$num" -gt 131072 ]; then
                stack_list_error "$entry" "stack size out of range 1..131072 B"
            fi
            stack_size[$name]="$num"
        elif [[ "$value" =~ ^[+-][0-9]+%$ ]]; then
            if [ "$num" -gt 1000 ] || { [ "${value:0:1}" == "-" ] && [ "$num" -gt 99 ]; }; then
                stack_list_error "$entry" "change out of range -99%..+1000%"
            fi
            stack_percent[$name]="${value:0:1}$num"
        elif [[ "$value" =~ ^[+-][0-9]+$ ]]; then
            if [ "$num" -gt 32767 ]; then
                stack_list_error "$entry" "change out of range -32767..+32767 B"
            fi
            stack_offset[$name]="${value:0:1}$num"
        else
            stack_list_error "$entry" "incorrect value (1K, 1K5, 2K, ..., 1536, -50%, +25%, -256, +512)"
        fi

        if [ "$name" == "*" ]; then
            if [ -n "${stack_size[$name]:-}" ]; then
                stack_list_error "$entry" "only relative change (-50%, +25%, -256, +512) is allowed for all programs"
            fi
            continue
        fi

        # not an error: the configuration can be shared by appsets, programs can be excluded
        known=0
        for prog in $program_list; do
            [ "$(prog_name "$prog")" == "$name" ] && known=1 && break
        done
        if [ $known -eq 0 ] && [ -z "${APPSET_TABLE_NAME:-}" ]; then
            echo "Warning: __PROGRAMS_STACK_LIST__: program '$name' is not in the appset" >&2
        fi
    done
}

function stack_list_error()
{
    echo "Error: __PROGRAMS_STACK_LIST__: '$1': $2" >&2
    exit 1
}

#-------------------------------------------------------------------------------
# @brief  Gets program list in the current directory. Folders are interpreted as
#         programs. Files are ignored.
# @param  $1    path to scan
# @return program list
#-------------------------------------------------------------------------------
function get_program_list()
{
    shopt -s nullglob

    for d in $1/programs/*/; do
        name="${d%/}"
        [[ "$name" == \#* ]] && continue
        [ -f "$d/Makefile.in" ] && echo "${name}"
    done

    for f in $1/programs/*.mk; do
        [[ "$f" == \#* ]] && continue
        echo "${f}"
    done
}

#-------------------------------------------------------------------------------
# @brief  Gets program list in the current directory. Folders are interpreted as
#         libraries. Files are ignored.
# @param  path to scan
# @return program list
#-------------------------------------------------------------------------------
function get_library_list()
{
    shopt -s nullglob

    for d in $1/libs/*/; do
        name="${d%/}"
        [[ "$name" == \#* ]] && continue
        [ -f "$d/Makefile.in" ] && echo "${name}"
    done

    for f in $1/libs/*.mk; do
        [[ "$f" == \#* ]] && continue
        echo "${f}"
    done
}

#-------------------------------------------------------------------------------
# @brief  Name of variable with root path of local program/library
# @param  path of program/library directory
# @return NAME of PROG_ROOT_NAME/LIB_ROOT_NAME (upper case, '-' and '.' -> '_')
#-------------------------------------------------------------------------------
function root_name()
{
    local name="${1##*/}"
    name="${name//[-.]/_}"
    echo "${name^^}"
}

#-------------------------------------------------------------------------------
# @brief  Creates empty Makefile
# @param  None
# @return None
#-------------------------------------------------------------------------------
function create_makefile_programs()
{
    echo '# Makefile for GNU make - file generated at build process'
    echo ''

    echo 'CSRC_PROGRAMS += $(GEN_PROG_DIR)/program_registration.c'

    echo 'HDRLOC_PROGRAMS += $(APP_PRG_LOC)'
    for prog in $program_list; do
        if [ -d "$prog" ]; then
            echo "PROG_ROOT_$(root_name "$prog") = \$(APP_PRG_LOC)/"
            echo '-include $(APP_PRG_LOC)/'"${prog##*/}"'/Makefile.in'
        else
            echo '-include $(APP_PRG_LOC)/'"${prog##*/}"
        fi
    done
}

#-------------------------------------------------------------------------------
# @brief  Creates empty Makefile
# @param  None
# @return None
#-------------------------------------------------------------------------------
function create_makefile_libs()
{
    echo ""
    echo '# libraries'
    echo 'HDRLOC_LIB += $(APP_LIB_LOC)'

    for lib in $library_list; do
        if [ -d "$lib" ]; then
            echo "LIB_ROOT_$(root_name "$lib") = \$(APP_LIB_LOC)/"
            echo '-include $(APP_LIB_LOC)/'"${lib##*/}"'/Makefile.in'
        else
            echo '-include $(APP_LIB_LOC)/'"${lib##*/}"
        fi
    done
}

#-------------------------------------------------------------------------------
# @brief  Creates program registration file
# @param  None
# @return None
#-------------------------------------------------------------------------------
function create_program_registration_file()
{
    echo '// file generated automatically at build process'
    echo ''
    echo '#include <stdint.h>'
    echo '#include <stddef.h>'
    echo '#include <stdio.h>'
    echo '#undef main'
    echo ''

    echo '#define _PROGMAN_EXTERN_C extern'
    echo ''

    echo '#define _IMPORT_PROGRAM(_name_)\'
    echo '        _PROGMAN_EXTERN_C const size_t __builtin_app_##_name_##_gs__;\'
    echo '        _PROGMAN_EXTERN_C const size_t __builtin_app_##_name_##_ss__;\'
    echo '        _PROGMAN_EXTERN_C const char *const *const __builtin_app_##_name_##_pref_ram__;\'
    echo '        _PROGMAN_EXTERN_C const uint32_t __builtin_app_##_name_##_flags__;\'
    echo '        _PROGMAN_EXTERN_C int __builtin_app_##_name_##_main(int, char**);'
    echo ''

    echo '#define _PROGRAM_ENTRY(_name_, _str_, _stack_size_, _stack_percent_, _stack_offset_)\'
    echo '{\'
    echo '        .name = _str_,\'
    echo '        .main = __builtin_app_##_name_##_main,\'
    echo '        .globals_size = &__builtin_app_##_name_##_gs__,\'
    echo '        .stack_size = &_stack_size_,\'
    echo '        .pref_ram = &__builtin_app_##_name_##_pref_ram__,\'
    echo '        .flags = &__builtin_app_##_name_##_flags__,\'
    echo '        .stack_percent = _stack_percent_,\'
    echo '        .stack_offset = _stack_offset_,\'
    echo '}'
    echo ''        

    echo 'typedef struct {'
    echo '        const char *name;'
    echo '        const size_t *globals_size;'
    echo '        const size_t *stack_size;'
    echo '        const char *const *const *pref_ram;'
    echo '        const uint32_t *flags;'
    echo '        int (*main)(int, char**);'
    echo '        int16_t stack_percent;'
    echo '        int16_t stack_offset;'
    echo '} _program_entry_t;'
    echo ''
    echo 'typedef struct {'
    echo '        const uint32_t magic;'
    echo '        const uint32_t number_of_programs;'
    echo '        const void *data_init_start;'
    echo '        void *data_start;'
    echo '        const uint32_t data_size;'
    echo '        void *bss_start;'
    echo '        const uint32_t bss_size;'
    echo '        const _program_entry_t program_entry[];'
    echo '} _program_table_desc_t;'
    echo ''

    for prog in $program_list; do
        echo "_IMPORT_PROGRAM($(prog_ident "$prog"));"
    done
    echo ''

    local name ident size
    for prog in $program_list; do
        name="$(prog_name "$prog")"
        if [ -n "${stack_size[$name]:-}" ]; then
            echo "static const size_t _stack_size_$(prog_ident "$prog") = ${stack_size[$name]}; // __PROGRAMS_STACK_LIST__"
        fi
    done
    echo ''

    echo 'extern void *__data_init_start;'
    echo 'extern void *__data_start;'
    echo 'extern void *__data_size;'
    echo 'extern void *__bss_start;'
    echo 'extern void *__bss_size;'
    echo ''

    echo 'const _program_table_desc_t _program_table_desc __attribute__((section (".program_descriptor_table"))) = {'
    echo "        .magic = 0x34565341, // ASV4"
    echo "        .number_of_programs = $(echo $program_list | wc -w),"
    echo "        .data_init_start = ((void *)&__data_init_start),"
    echo "        .data_start = ((void *)&__data_start),"
    echo "        .data_size = ((size_t)&__data_size),"
    echo "        .bss_start = ((void *)&__bss_start),"
    echo "        .bss_size = ((size_t)&__bss_size),"
    echo "        .program_entry = {"
    for prog in $program_list; do
        name="$(prog_name "$prog")"
        ident="$(prog_ident "$prog")"
        size="__builtin_app_${ident}_ss__"
        [ -n "${stack_size[$name]:-}" ] && size="_stack_size_${ident}"
        local key="$name"
        [ -z "${stack_entry[$name]:-}" ] && key="*"
        echo "                _PROGRAM_ENTRY($ident, \"$name\", $size, ${stack_percent[$key]:-0}, ${stack_offset[$key]:-0}),"
    done
    echo "        }"
    echo "};"
    echo ''

    if [ -n "${APPSET_TABLE_NAME:-}" ]; then
        echo '#if __PROJ_APPSET_TABLE_ADDRESS__ == 0'
        echo '// other appset linked with kernel (POSIX simulator, SIM_APPSETS): siminit finds the table'
        echo '// in the section of linked appsets and mounts it (appsetfs on memblock device of the table)'
        echo 'static const struct {'
        echo '        const void *table;'
        echo '        uint32_t size;'
        echo '        const char *name;'
        echo '} _program_table_ref __attribute__((section("dnx_appset_tables"), used)) = {'
        echo '        .table = &_program_table_desc,'
        echo "        .size = sizeof(_program_table_desc_t) + $(echo $program_list | wc -w) * sizeof(_program_entry_t),"
        echo "        .name = \"${APPSET_TABLE_NAME}\","
        echo '};'
        echo '#endif'
        echo ''
    fi

    echo "// function never called"
    echo "int main(void) {"
    echo "        _program_table_desc.program_entry->main(0, NULL);"
    echo "        return 0;"
    echo "}"
}

#-------------------------------------------------------------------------------
# @brief  Creates linker script
# @param  None
# @return None
#-------------------------------------------------------------------------------
function create_linker_scirpt_file()
{
    echo "SEARCH_DIR(\"$script_dir\");"

    echo "MEMORY"
    echo "{"
    echo "   rom (rx)  : org = $appset_rom_section_address, len = $appset_rom_section_size"
    echo "   ram (rwx) : org = $appset_ram_section_address, len = $appset_ram_section_size"
    echo "}"

    echo "INCLUDE memory_layout.ld"
}

#-------------------------------------------------------------------------------
# @brief  Script main function
# @param  1st argument
# @return None
#-------------------------------------------------------------------------------
function main()
{
    check_args "$1" "$2" "$3" "$4" "$5"

    if [ "$3" == "*" ]; then
        program_list=$(get_program_list "$1")
        program_list=$(filter_list "${program_list}" "$4")
    else
        program_list=$(filter_list "$3" "$4")
    fi

    check_program_identifiers
    parse_stack_list "${PROGRAMS_STACK_LIST:-}"

    library_list=$(get_library_list "$1")

    { create_makefile_programs "$3"; create_makefile_libs; } > "$2/$Makefile_name"
    create_program_registration_file "$3" > "$2/$program_registration_file_name"
    create_linker_scirpt_file "$3" > "$2/$linker_script_file_name"
}

main "$1" "$2" "$3" "$4" "$5"

