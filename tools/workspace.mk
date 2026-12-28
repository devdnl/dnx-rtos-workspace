# Core of the workspace Makefile for GNU make (tools/workspace.mk)
####################################################################################################
#
# MIT License
# 
# Copyright (C) 2025 Daniel Zorychta <daniel.zorychta@gmail.com>
# 
# Permission is hereby granted, free of charge, to any person obtaining
# a copy of this software and associated documentation files (the
# "Software"), to deal in the Software without restriction, including
# without limitation the rights to use, copy, modify, merge, publish,
# distribute, sublicense, and/or sell copies of the Software, and to
# permit persons to whom the Software is furnished to do so, subject to
# the following conditions:
# 
# The above copyright notice and this permission notice shall be included
# in all copies or substantial portions of the Software.
# 
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
# OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
# THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR
# OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
# ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
# OTHER DEALINGS IN THE SOFTWARE.
#
####################################################################################################

#
# This file belongs to the workspace and is updated with it, do not edit it. The Makefile of the
# workspace selects the project (PROJECT, PROJECT_DIR = projects/<PROJECT>) and includes its Makefile
# projects/<PROJECT>/project.mk, which sets its settings (variables of this file defined by ?=) and
# includes this file:
#
#     include tools/workspace.mk
#
# and then defines targets of its partitions (kernel, appsets, romfs, drvset, update package) by the
# macros of this file (build_kernel, build_appset, build_sim_kernel, build_sim_appset, build_romfs,
# build_drvset, check_drvset, merge_hex, dist_files, dist_pack, licenses_report, install_hex,
# config_*). The targets belong to the project: the reference project "example" has them in its
# files (copy them to a new project and edit them freely):
#
#     include $(PROJECT_DIR)/target_app.mk       application (app-kernel, app-appset, app-romfs,
#                                                drvset)
#     include $(PROJECT_DIR)/target_btl.mk       bootloader (btl-kernel, btl-appset), with
#                                                application: build-all, install
#     include $(PROJECT_DIR)/target_sim.mk       POSIX simulator (sim-kernel, sim-appset, sim-romfs)
#     include $(PROJECT_DIR)/target_test_sim.mk  tests in POSIX simulator (needs target_sim.mk)
#
# Logic shared by projects belongs to the macros of this file, so fixes reach all projects with the
# update of the workspace. Help of the project is added by "help ::"
# rules, additional cleaning by "clean ::" rules (run after cleaning of this file).
####################################################################################################

#---------------------------------------------------------------------------------------------------
# SETTINGS (defaults, set in the project Makefile before include)
#---------------------------------------------------------------------------------------------------
# name and directory of the project (set by the Makefile of the workspace), configurations of
# partitions (<CONFIG_ROOT>/<name>) and build directory of the project; paths relative to the
# workspace or absolute
PROJECT         ?= example
PROJECT_DIR     ?= projects/$(PROJECT)
CONFIG_ROOT     ?= $(PROJECT_DIR)/config
TARGET_DIR_NAME ?= build/$(PROJECT)
TOOLCHAIN       ?= arm-none-eabi-

# definitions of the project added to build/defs.h of each appset (board and simulator), e.g.
# APPSET_DEFS = STEROWNIK HW_REV=2 gives "#define STEROWNIK" and "#define HW_REV 2"; an appset can
# have own definitions by a target-specific variable: build-btl-appset : APPSET_DEFS += BOOTLOADER
APPSET_DEFS     ?=

# definitions given by a product to the project (make of the project started by the macro
# project_make of the product, e.g. PRODUCT_DEFS="MACHINE_X HW_REV=2"), added to APPSET_DEFS; the
# project does not set it
PRODUCT_DEFS    ?=

# modules of board scripts of the POSIX simulator: models of the workspace (require("models.<name>")
# in a board script of a project, e.g. projects/<name>/sim-env/boards/<board>.lua), directories
# separated by ':'
export DNX_SIM_PATH ?= $(CURDIR)/sim-env

#---------------------------------------------------------------------------------------------------
# BASIC PROGRAMS DEFINITIONS
#---------------------------------------------------------------------------------------------------
SHELL           = /bin/bash
ECHO           ?= /bin/echo -e
REMOVE         ?= /bin/rm -rf
COPY           ?= /bin/cp -r
RENAME         ?= /bin/mv
MOVE           ?= /bin/mv
MKDIR          ?= /bin/mkdir -p
CAT            ?= /bin/cat
SREC_CAT       ?= /bin/srec_cat
GREP           ?= /bin/grep
SIZEOF         ?= /usr/bin/stat -c %s
WC             ?= /usr/bin/wc
PYTHON3        ?= /usr/bin/python3
MD5SUM         ?= /usr/bin/md5sum
OBJCOPY        ?= $(TOOLCHAIN)objcopy
OBJDUMP        ?= $(TOOLCHAIN)objdump
SIZE           ?= $(TOOLCHAIN)size
CONFIGTOOL     ?= $(SHELL) ./kernel/tools/configtool.sh
FLASH_CPU      ?= $(SHELL) ./tools/flash.sh
MKFPKG         ?= $(PYTHON3) ./kernel/tools/mkfpkg.py
APPSET_BASE    ?= tools/appset
APPSETEDIT     ?= lua ./tools/appset/appsetedit.lua
ROMFS_BASE     ?= tools/romfs
MKLINKERSCRIPT ?= $(SHELL) ./tools/create_linker_script.sh
SYNCDIR        ?= $(PYTHON3) ./kernel/tools/syncdir.py
LICENSES       ?= $(PYTHON3) ./kernel/tools/licenses.py
WORKSPACE_SYNC ?= $(PYTHON3) ./tools/workspace_sync.py
INITCHECK      ?= $(PYTHON3) ./tools/initcheck.py

#---------------------------------------------------------------------------------------------------
# MACROS
#---------------------------------------------------------------------------------------------------
# defines VALUES
EMPTY :=
SPACE := $(EMPTY) $(EMPTY)

# defines this makefile name
THIS_MAKEFILE = $(firstword $(MAKEFILE_LIST))

# path of the workspace (relative or absolute) seen from a directory of the workspace one level
# down (kernel/, tools/)
ws_up = $(if $(filter /%,$(1)),$(1),../$(1))

# configuration directory of the given configuration name
config_dir = $(CONFIG_ROOT)/$(strip $(1))

# argument of drvset build with configuration of drvset modules: configuration name, empty when
# the configuration does not exist ($(CONFIG_ROOT)/<name>/config.h)
drvset_config = $(if $(wildcard $(call config_dir,$(1))/config.h),DRVSET_CONFIG_DIR=$(call config_dir,$(1)))

# appset mode of the kernel configuration (name, __OS_APPSET_MODE__ of os/os_flags.h): 0 separate
# appset partition, 1 appset linked with kernel, 2 single application (mini mode); APPSET_MODE given
# to make (e.g. make build-example-sim APPSET_MODE=1, tests) overrides the configuration: the kernel
# is built with its copy in $(TARGET_DIR_NAME)/kconfig/<name>
appset_mode = $(or $(APPSET_MODE),$(shell sed -n 's/^.define[[:space:]]\+__OS_APPSET_MODE__[[:space:]]\+\([0-9]\+\).*/\1/p' \
              $(call config_dir,$(1))/os/os_flags.h 2>/dev/null),0)

# not empty when the appset of the kernel configuration (name) is linked with kernel (modes 1, 2)
appset_linked = $(filter 1 2,$(call appset_mode,$(1)))

# the second argument when the appset of the kernel configuration (first argument) is a separate
# partition (mode 0), e.g. files of merge_hex: $(call appset_part, app-kernel, app-appset.hex)
appset_part = $(if $(call appset_linked,$(1)),,$(2))

# flags of the kernel configuration overridden for a build: KERNEL_FLAGS="__FLAG__=<value> ..." given
# to make (values without spaces, e.g. builds of tests); a flag that does not exist stops the build
KERNEL_FLAGS ?=

# configuration directory used to build the kernel (name): the configuration, or its copy with
# __OS_APPSET_MODE__ of APPSET_MODE and flags of KERNEL_FLAGS
kernel_config_dir = $(if $(strip $(APPSET_MODE) $(KERNEL_FLAGS)),$(TARGET_DIR_NAME)/kconfig/$(strip $(1)),$(call config_dir,$(1)))

# define macro used to create the copy of kernel configuration with APPSET_MODE and KERNEL_FLAGS (name)
define kernel_config_prepare
	$(if $(strip $(APPSET_MODE) $(KERNEL_FLAGS)),$(REMOVE) $(call kernel_config_dir,$(1)) && $(MKDIR) $(TARGET_DIR_NAME)/kconfig \
	  && $(COPY) $(call config_dir,$(1)) $(call kernel_config_dir,$(1)),true)
	$(if $(APPSET_MODE),sed -i 's/^\(.define[[:space:]]\+__OS_APPSET_MODE__[[:space:]]\+\)[0-9]\+/\1$(APPSET_MODE)/' \
	     $(call kernel_config_dir,$(1))/os/os_flags.h,true)
	for f in $(KERNEL_FLAGS); do n=$${f%%=*}; v=$${f#*=}; \
	  files=$$($(GREP) -rlE "^#define[[:space:]]+$$n[[:space:]]" $(call kernel_config_dir,$(1))); \
	  if [ -z "$$files" ]; then $(ECHO) "Error: KERNEL_FLAGS: flag $$n not found"; exit 1; fi; \
	  sed -i -e "s|^\(#define[[:space:]]\+$$n[[:space:]]\+\).*|\1$$v|" -e "s|^$$n=.*|$$n=$$v|" $$files || exit 1; \
	done
endef

# define macro used to stop a target of the appset partition when the appset is linked with kernel:
# kernel configuration name, e.g. install-app-appset
define appset_part_check
	$(if $(call appset_linked,$(1)),$(ECHO) "Appset is linked with kernel $(strip $(1)) (appset mode \
	  $(call appset_mode,$(1))): it is a part of the kernel image" && exit 1,true)
endef

# define macro used to make appset (tools/appset): appset directory, configuration directory, build
# directory, board name, project options, symbol of program table (POSIX simulator), appset mode
define appset_make
	$(MAKE) -C $(APPSET_BASE) -s -j 1 -fMakefile all APPSET_DIR=$(strip $(1)) CONFIG_DIR=$(strip $(2)) \
	  BUILD_DIR=$(strip $(3)) BOARD_NAME=$(strip $(4)) PROJECT_OPTS=$(strip $(5)) \
	  $(if $(strip $(6)),TABLE_SYMBOL=$(strip $(6))) APPSET_MODE=$(or $(strip $(7)),0) \
	  APPSET_DEFS="$(strip $(APPSET_DEFS) $(PRODUCT_DEFS))"
endef

# define macro used to create headers of drivers ($(TARGET_DIR_NAME)/ioctl) without building the
# kernel: kernel configuration directory (appset linked with kernel is built before the kernel)
define kernel_ioctl
	$(REMOVE) kernel/build/ioctl
	$(MAKE) -C kernel -s -j 1 -fMakefile ioctl CONFIG_DIR=$(call ws_up,$(strip $(1)))
	$(MKDIR) $(TARGET_DIR_NAME)/ioctl
	$(SYNCDIR) kernel/build/ioctl/ $(TARGET_DIR_NAME)/ioctl/
endef

# define macro used to build kernel: kernel configuration name ($(CONFIG_ROOT)/<name>); in appset
# modes 1 and 2 (__OS_APPSET_MODE__) the appset is linked with the kernel and built before it:
# appset directory, appset configuration name (build $(TARGET_DIR_NAME)/<name>, <name>.files),
# board name, project options. Outputs $(TARGET_DIR_NAME)/<kernel configuration>.hex, .elf, .bin
define build_kernel
	$(eval $@_APP_NAME = $(strip $(1)))
	$(eval $@_KCFG = $(call kernel_config_dir,${$@_APP_NAME}))
	$(eval $@_MODE = $(call appset_mode,${$@_APP_NAME}))
	$(eval $@_APPSET_BUILD = $(TARGET_DIR_NAME)/$(strip $(3)))
	$(ECHO) "Start building dnx RTOS image..."
	$(call kernel_config_prepare,${$@_APP_NAME})
	$(MKLINKERSCRIPT) ${$@_KCFG}/custom_linker_script.h ${$@_KCFG}/custom_linker_script.ld
	$(if $(call appset_linked,${$@_APP_NAME}),$(if $(strip $(2)),true,$(ECHO) "Error: appset mode ${$@_MODE} of \
	  ${$@_APP_NAME}: appset of the kernel is not given (build_kernel)" && exit 1))
	$(if $(call appset_linked,${$@_APP_NAME}),$(ECHO) "Building appset $(strip $(2)) linked with kernel (appset mode ${$@_MODE})...")
	$(if $(call appset_linked,${$@_APP_NAME}),$(call kernel_ioctl,${$@_KCFG}))
	$(if $(call appset_linked,${$@_APP_NAME}),$(call appset_make,$(2),$(call config_dir,$(3)),${$@_APPSET_BUILD},$(4),$(5),,${$@_MODE}))
	$(if $(call appset_linked,${$@_APP_NAME}),$(COPY) ${$@_APPSET_BUILD}/output/appset.files $(TARGET_DIR_NAME)/$(strip $(3)).files)
	$(REMOVE) kernel/build/ioctl
	$(MAKE) -C kernel -s -j 1 -fMakefile all CONFIG_DIR=$(call ws_up,${$@_KCFG}) $(if $(call appset_linked,${$@_APP_NAME}),\
	  APPSET_OBJ=$(call ws_up,${$@_APPSET_BUILD})/output/appset.o \
	  APPSET_SYSCALLS=$(call ws_up,${$@_APPSET_BUILD})/output/appset.syscalls)
	$(COPY) kernel/build/output/dnx.hex $(TARGET_DIR_NAME)/${$@_APP_NAME}.hex
	$(COPY) kernel/build/output/dnx.elf $(TARGET_DIR_NAME)/${$@_APP_NAME}.elf
	$(COPY) kernel/build/output/dnx.bin $(TARGET_DIR_NAME)/${$@_APP_NAME}.bin
	$(COPY) kernel/build/output/dnx.files $(TARGET_DIR_NAME)/${$@_APP_NAME}.files
	$(MKDIR) $(TARGET_DIR_NAME)/ioctl
	$(SYNCDIR) kernel/build/ioctl/ $(TARGET_DIR_NAME)/ioctl/
	$(REMOVE) kernel/build/ioctl
endef

# define macro used to run make of another project of the workspace, e.g. a product built from
# projects of its parts (processors): project name (projects/<name>), targets of the project,
# variables of make (optional), e.g.
#     @$(call project_make, wlm, build-wlm-app, PRODUCT_DEFS="MACHINE_X HW_REV=2")
# The project is built with its own settings and outputs ($(TARGET_DIR_NAME) of the project:
# build/<name>), variables of the command line of make are passed to it (e.g. SREC_CAT)
project_make = WS_PROJECT_MAKE=1 PROJECT=$(strip $(1)) PROJECT_DIR=projects/$(strip $(1)) \
               $(MAKE) --no-print-directory -f Makefile $(2) $(3)

# define macro used to build appset: appset directory (programs, libs), configuration name
# ($(CONFIG_ROOT)/<name>), board name, project options, kernel configuration name (optional: the
# appset linked with kernel, appset modes 1 and 2, is built with the kernel by build_kernel); build
# directory is $(TARGET_DIR_NAME)/<configuration name>
define build_appset
	$(eval $@_APP_NAME = $(1))
	$(eval $@_CONFIG_NAME = $(strip $(2)))
	$(eval $@_BOARD_NAME = $(3))
	$(eval $@_PROJECT_OPTS = $(4))
	$(eval $@_LINKED = $(if $(strip $(5)),$(call appset_linked,$(5))))
	$(if ${$@_LINKED},$(ECHO) "Appset $(strip ${$@_APP_NAME}) is linked with kernel $(strip $(5)) (appset mode \
	  $(call appset_mode,$(5))): built with the kernel")
	$(if ${$@_LINKED},,$(call appset_make,${$@_APP_NAME},$(call config_dir,${$@_CONFIG_NAME}),$(TARGET_DIR_NAME)/${$@_CONFIG_NAME},${$@_BOARD_NAME},${$@_PROJECT_OPTS}))
	$(if ${$@_LINKED},,$(COPY) $(TARGET_DIR_NAME)/${$@_CONFIG_NAME}/output/appset.hex $(TARGET_DIR_NAME)/${$@_CONFIG_NAME}.hex)
	$(if ${$@_LINKED},,$(COPY) $(TARGET_DIR_NAME)/${$@_CONFIG_NAME}/output/appset.elf $(TARGET_DIR_NAME)/${$@_CONFIG_NAME}.elf)
	$(if ${$@_LINKED},,$(COPY) $(TARGET_DIR_NAME)/${$@_CONFIG_NAME}/output/appset.bin $(TARGET_DIR_NAME)/${$@_CONFIG_NAME}.bin)
	$(if ${$@_LINKED},,$(COPY) $(TARGET_DIR_NAME)/${$@_CONFIG_NAME}/output/appset.files $(TARGET_DIR_NAME)/${$@_CONFIG_NAME}.files)
endef

# define macro used to build POSIX simulator kernel: kernel configuration name; in appset modes 1
# and 2 (__OS_APPSET_MODE__) the appsets are linked with the kernel and built before it: appset
# directory, appset configuration directory (main appset: build $(TARGET_DIR_NAME)/sim-appset, object
# sim-appset.o), other appsets (entries of SIM_APPSETS, objects sim-<name>.o)
define build_sim_kernel
	$(eval $@_APP_NAME = $(strip $(1)))
	$(eval $@_KCFG = $(call kernel_config_dir,${$@_APP_NAME}))
	$(eval $@_MODE = $(call appset_mode,${$@_APP_NAME}))
	$(eval $@_OTHERS = $(strip $(4)))
	$(ECHO) "Start building dnx RTOS simulator kernel..."
	$(call kernel_config_prepare,${$@_APP_NAME})
	$(if $(call appset_linked,${$@_APP_NAME}),$(if $(strip $(2)),true,$(ECHO) "Error: appset mode ${$@_MODE} of \
	  ${$@_APP_NAME}: appset of the kernel is not given (build_sim_kernel)" && exit 1))
	$(if $(and $(filter 2,${$@_MODE}),${$@_OTHERS}),$(ECHO) "Error: appset mode 2 (single application): \
	  other appsets of the simulator are not supported (SIM_APPSETS)" && exit 1)
	$(if $(call appset_linked,${$@_APP_NAME}),$(call kernel_ioctl,${$@_KCFG}))
	$(if $(call appset_linked,${$@_APP_NAME}),$(call sim_appset_linked,$(2),$(3),sim-appset,_program_table_desc,${$@_MODE}))
	$(if $(call appset_linked,${$@_APP_NAME}),$(foreach a,${$@_OTHERS},$(call sim_appset_linked,$(call sim_appset_dir,$(a)),\
	  $(call sim_appset_config,$(a)),$(call sim_appset_name,$(a)),$(call sim_appset_symbol,$(a)),${$@_MODE});))
	$(REMOVE) kernel/build/ioctl
	$(MAKE) -C kernel -s -j 1 -fMakefile all CONFIG_DIR=$(call ws_up,${$@_KCFG}) $(if $(call appset_linked,${$@_APP_NAME}),\
	  APPSET_OBJ=$(call ws_up,$(TARGET_DIR_NAME))/sim-appset.o \
	  APPSET_SYSCALLS="$(foreach n,sim-appset $(foreach a,${$@_OTHERS},$(call sim_appset_name,$(a))),\
	  $(call ws_up,$(TARGET_DIR_NAME))/$(n).syscalls)")
	$(COPY) kernel/build/output/dnx.a $(TARGET_DIR_NAME)/${$@_APP_NAME}.a
	$(COPY) kernel/build/output/dnx.files $(TARGET_DIR_NAME)/${$@_APP_NAME}.files
	$(MKDIR) $(TARGET_DIR_NAME)/ioctl
	$(SYNCDIR) kernel/build/ioctl/ $(TARGET_DIR_NAME)/ioctl/
	$(REMOVE) kernel/build/ioctl
endef

# define macro used to build POSIX simulator appset linked with kernel (appset modes 1, 2): appset
# directory, configuration directory, build name ($(TARGET_DIR_NAME)/<name>, <name>.o,
# <name>.syscalls), symbol of program table, appset mode
define sim_appset_linked
	$(call appset_make,$(1),$(2),$(TARGET_DIR_NAME)/$(strip $(3)),posix,sim,$(4),$(5)) && \
	$(COPY) $(TARGET_DIR_NAME)/$(strip $(3))/output/appset.o $(TARGET_DIR_NAME)/$(strip $(3)).o && \
	$(COPY) $(TARGET_DIR_NAME)/$(strip $(3))/output/appset.syscalls $(TARGET_DIR_NAME)/$(strip $(3)).syscalls && \
	$(COPY) $(TARGET_DIR_NAME)/$(strip $(3))/output/appset.files $(TARGET_DIR_NAME)/$(strip $(3)).files
endef

# define macro used to build POSIX simulator appset: appset directory, configuration directory,
# build name ($(TARGET_DIR_NAME)/<name> and <name>.o), symbol of program table, kernel configuration
# name (optional: the appset linked with kernel, appset modes 1 and 2, is built with the kernel by
# build_sim_kernel)
define build_sim_appset
	$(eval $@_APP_NAME = $(1))
	$(eval $@_CONFIG_DIR = $(2))
	$(eval $@_BUILD_NAME = $(strip $(3)))
	$(eval $@_TABLE_SYMBOL = $(4))
	$(eval $@_LINKED = $(if $(strip $(5)),$(call appset_linked,$(5))))
	$(if ${$@_LINKED},$(ECHO) "Appset $(strip ${$@_APP_NAME}) is linked with kernel $(strip $(5)) (appset mode \
	  $(call appset_mode,$(5))): built with the kernel")
	$(if ${$@_LINKED},,$(call appset_make,${$@_APP_NAME},${$@_CONFIG_DIR},$(TARGET_DIR_NAME)/${$@_BUILD_NAME},posix,sim,${$@_TABLE_SYMBOL}))
	$(if ${$@_LINKED},,$(COPY) $(TARGET_DIR_NAME)/${$@_BUILD_NAME}/output/appset.o $(TARGET_DIR_NAME)/${$@_BUILD_NAME}.o)
	$(if ${$@_LINKED},,$(COPY) $(TARGET_DIR_NAME)/${$@_BUILD_NAME}/output/appset.files $(TARGET_DIR_NAME)/${$@_BUILD_NAME}.files)
endef

# other appsets of the POSIX simulator (entry: <appset directory>[:<configuration directory>]):
# fields of entry, build name, table symbol
sim_appset_dir    = $(word 1,$(subst :, ,$(1)))
sim_appset_config = $(or $(word 2,$(subst :, ,$(1))),$(call config_dir,sim-appset))
sim_appset_name   = sim-$(notdir $(abspath $(call sim_appset_dir,$(1))))
sim_appset_symbol = _program_table_desc_$(subst .,_,$(subst -,_,$(notdir $(abspath $(call sim_appset_dir,$(1))))))

# rule building one of other appsets of the POSIX simulator: entry of SIM_APPSETS
define sim_appset_rule
.PHONY : build-$(call sim_appset_name,$(1))
build-$(call sim_appset_name,$(1)) : _build_prepare
	@if [ ! -d "$(call sim_appset_dir,$(1))" ]; then $$(ECHO) "SIM_APPSETS: appset directory not found: $(call sim_appset_dir,$(1))"; exit 1; fi
	@if [ ! -f "$(call sim_appset_config,$(1))/config.h" ]; then $$(ECHO) "SIM_APPSETS: configuration not found: $(call sim_appset_config,$(1))"; exit 1; fi
	@if [ "$(call sim_appset_name,$(1))" = "sim-appset" ]; then $$(ECHO) "SIM_APPSETS: appset directory name 'appset' is used by the main appset: $(call sim_appset_dir,$(1))"; exit 1; fi
	@$$(ECHO) "Building simulator appset $(call sim_appset_dir,$(1)) ($(call sim_appset_config,$(1)))..."
	@$$(call build_sim_appset, $(call sim_appset_dir,$(1)), $(call sim_appset_config,$(1)), $(call sim_appset_name,$(1)), $(call sim_appset_symbol,$(1)), $(SIM_KERNEL_CONFIG))
endef

# define macro used to create ROMFS: directory with files of the image, configuration name
# ($(CONFIG_ROOT)/<name>), build directory is $(TARGET_DIR_NAME)/<configuration name>
define build_romfs
	$(eval $@_ROMFS_NAME = $(1))
	$(eval $@_CONFIG_NAME = $(2))
	$(MAKE) -C $(ROMFS_BASE) -s -j 1 -fMakefile all ROMFS_DIR=${$@_ROMFS_NAME} CONFIG_DIR=$(call config_dir,${$@_CONFIG_NAME}) BUILD_DIR=$(TARGET_DIR_NAME)/${$@_CONFIG_NAME}
	$(COPY) $(TARGET_DIR_NAME)/${$@_CONFIG_NAME}/romfs.bin $(TARGET_DIR_NAME)/${$@_CONFIG_NAME}.bin
	$(COPY) $(TARGET_DIR_NAME)/${$@_CONFIG_NAME}/romfs.hex $(TARGET_DIR_NAME)/${$@_CONFIG_NAME}.hex
endef

# define macro used to merge hex files in one: output name ($(TARGET_DIR_NAME)/<name>), names of
# input hex files in $(TARGET_DIR_NAME), e.g.
#     @$(call merge_hex, $(PROJECT)_app.hex, app-kernel.hex app-appset.hex app-romfs.hex)
define merge_hex
	$(SREC_CAT) $(foreach f,$(2),$(TARGET_DIR_NAME)/$(f) -Intel) -o $(TARGET_DIR_NAME)/$(strip $(1)) -Intel
endef

# define macro used to prepare files of update package (FPKG) in $(TARGET_DIR_NAME)/<name>-dist:
# package name, directory with additional files of the package (copied, optional), files of
# $(TARGET_DIR_NAME) added to the package: <file>:<name in package>, e.g.
#     @$(call dist_files, app, $(APP_DIST_DIR), app-kernel.bin:app-kernel.bin)
# other files can be added to the directory before the package is created (dist_pack)
define dist_files
	$(eval $@_NAME = $(strip $(1)))
	$(eval $@_SRC = $(strip $(2)))
	$(REMOVE) $(TARGET_DIR_NAME)/${$@_NAME}-dist
	$(if ${$@_SRC},$(COPY) -R ${$@_SRC} $(TARGET_DIR_NAME)/${$@_NAME}-dist,$(MKDIR) $(TARGET_DIR_NAME)/${$@_NAME}-dist)
	$(foreach f,$(3),$(COPY) $(TARGET_DIR_NAME)/$(word 1,$(subst :, ,$(f))) $(TARGET_DIR_NAME)/${$@_NAME}-dist/$(word 2,$(subst :, ,$(f)));)
endef

# define macro used to create update package (FPKG) $(TARGET_DIR_NAME)/$(PROJECT)-<name>.fpkg from
# files prepared by dist_files: package name
define dist_pack
	$(MKFPKG) $(TARGET_DIR_NAME)/$(strip $(1))-dist $(TARGET_DIR_NAME)/$(PROJECT)-$(strip $(1)).fpkg
endef

# define macro used to build drvset partition (drivers built separately from the kernel,
# tools/drvset): directory with Makefile.in of drivers, kernel configuration name, configuration
# name of drvset modules (used when $(CONFIG_ROOT)/<name>/config.h exists), build name (directory
# $(TARGET_DIR_NAME)/<name>, outputs <name>.hex, <name>.elf, <name>.bin)
define build_drvset
	$(eval $@_DIR = $(strip $(1)))
	$(eval $@_KERNEL_CONFIG = $(strip $(2)))
	$(eval $@_DRVSET_CONFIG = $(strip $(3)))
	$(eval $@_NAME = $(strip $(4)))
	$(MAKE) -C tools/drvset -s -fMakefile all DRVSET_DIR=${$@_DIR} CONFIG_DIR=$(call config_dir,${$@_KERNEL_CONFIG}) $(call drvset_config,${$@_DRVSET_CONFIG}) BUILD_DIR=$(TARGET_DIR_NAME)/${$@_NAME}
	$(COPY) $(TARGET_DIR_NAME)/${$@_NAME}/output/drvset.hex $(TARGET_DIR_NAME)/${$@_NAME}.hex
	$(COPY) $(TARGET_DIR_NAME)/${$@_NAME}/output/drvset.elf $(TARGET_DIR_NAME)/${$@_NAME}.elf
	$(COPY) $(TARGET_DIR_NAME)/${$@_NAME}/output/drvset.bin $(TARGET_DIR_NAME)/${$@_NAME}.bin
endef

# define macro used to check drvset partition built by build_drvset against the kernel image:
# directory with Makefile.in of drivers, kernel configuration name, configuration name of drvset
# modules, build name, kernel image (ELF)
define check_drvset
	$(eval $@_DIR = $(strip $(1)))
	$(eval $@_KERNEL_CONFIG = $(strip $(2)))
	$(eval $@_DRVSET_CONFIG = $(strip $(3)))
	$(eval $@_NAME = $(strip $(4)))
	$(MAKE) -C tools/drvset -s -fMakefile check DRVSET_DIR=${$@_DIR} CONFIG_DIR=$(call config_dir,${$@_KERNEL_CONFIG}) $(call drvset_config,${$@_DRVSET_CONFIG}) BUILD_DIR=$(TARGET_DIR_NAME)/${$@_NAME} KERNEL_ELF=$(strip $(5))
endef

# define macro used to create licenses of build: output name ($(TARGET_DIR_NAME)/<name>.spdx and
# <name>-licenses.txt.gz), document name, lists of source files (*.files of kernel and appsets),
# directories of appsets outside the workspace (files without LICENSE.spdx are reported)
define licenses_report
	$(eval $@_NAME = $(strip $(1)))
	$(eval $@_TITLE = $(strip $(2)))
	$(eval $@_FILES = $(3))
	$(eval $@_ROOTS = $(4))
	$(ECHO) "Creating licenses of ${$@_TITLE}: $(TARGET_DIR_NAME)/${$@_NAME}.spdx, $(TARGET_DIR_NAME)/${$@_NAME}-licenses.txt.gz"
	$(LICENSES) report -o $(TARGET_DIR_NAME)/${$@_NAME} -n "${$@_TITLE}" -r $(CURDIR) $(addprefix -r ,${$@_ROOTS}) ${$@_FILES}
endef

# define macro used to check start configuration of service manager initsys on PC
# (tools/initcheck.py): kernel configuration name ($(CONFIG_ROOT)/<name>), appset directory, romfs
# directory; unit files are checked in the simulator ($(TARGET_DIR_NAME)/dnx-sim, make build-sim),
# without simulator only arguments of __OS_INIT_PROG__ are checked
define initcheck
	$(eval $@_CONFIG_NAME = $(strip $(1)))
	$(eval $@_APPSET_DIR = $(strip $(2)))
	$(eval $@_ROMFS_DIR = $(strip $(3)))
	$(eval $@_SIM = $(TARGET_DIR_NAME)/dnx-sim)
	$(if $(wildcard ${$@_SIM}),,$(ECHO) "Simulator not built (make build-sim): unit files are not checked.")
	$(INITCHECK) --config $(call config_dir,${$@_CONFIG_NAME}) --appset ${$@_APPSET_DIR} --romfs-dir ${$@_ROMFS_DIR} \
	    --sim ${$@_SIM} --rom $(TARGET_DIR_NAME)/$(or $(SIM_ROMFS_CONFIG),sim-romfs).bin \
	    $(if $(wildcard ${$@_SIM}),,--no-sim)
endef

# define macro to clean appset: configuration name (build directory)
define clean_appset
	$(eval $@_CONFIG_NAME = $(1))
	$(ECHO) -n "Cleaning ${$@_CONFIG_NAME} files: "
	$(MAKE) -C $(APPSET_BASE) -s -j 1 -fMakefile clean BUILD_DIR=$(TARGET_DIR_NAME)/${$@_CONFIG_NAME}
endef

# define macro to clean kernel
define clean_kernel
	$(ECHO) -n "Cleaning kernel files: "
	$(MAKE) -C kernel -s -j 1 -fMakefile clean
endef

# define macro to clean romfs: configuration name (build directory)
define clean_romfs
	$(eval $@_CONFIG_NAME = $(1))
	$(ECHO) "Cleaning ${$@_CONFIG_NAME}..."
	$(MAKE) -C $(ROMFS_BASE) -s -j 1 -fMakefile clean BUILD_DIR=$(TARGET_DIR_NAME)/${$@_CONFIG_NAME}
endef

# define macro install
define install_hex
	$(eval $@_HEX_FILE = $(1))
	$(FLASH_CPU) $(call ws_up,$(TARGET_DIR_NAME))/${$@_HEX_FILE}
endef

# define macro used to configure kernel
define config_kernel
	$(eval $@_CONFIG_NAME = $(1))
	$(CONFIGTOOL) $(call config_dir,${$@_CONFIG_NAME})/config.h
endef

# define macro used to configure appset
define config_appset
	$(eval $@_CONFIG_NAME = $(1))
	$(CONFIGTOOL) $(call config_dir,${$@_CONFIG_NAME})/config.h
endef

# define macro used to edit programs and libraries of appset (tools/appset/appsetedit.lua): appset
# directory
define edit_appset
	$(APPSETEDIT) $(strip $(1))
endef

# define macro used to configure drvset modules
define config_drvset
	$(eval $@_CONFIG_NAME = $(1))
	$(CONFIGTOOL) $(call config_dir,${$@_CONFIG_NAME})/config.h
endef

# define macro used to configure romfs
define config_romfs
	$(eval $@_CONFIG_NAME = $(1))
	$(CONFIGTOOL) $(call config_dir,${$@_CONFIG_NAME})/config.h
endef

####################################################################################################
# targets of the workspace
####################################################################################################
# help is the default target (unless the project Makefile defines a target before include)
ifeq ($(.DEFAULT_GOAL),)
.DEFAULT_GOAL := help
endif

# help of the workspace (make help without a project: help-workspace and help of each project with
# WS_HELP_PART=1, only the title of the project before its targets)
define ws_help
	@$(ECHO) "Workspace targets:"
	@$(ECHO) "   help                help of all projects (help-<project> or PROJECT=<name>: one project)"
	@$(ECHO) "   clean               clean workspace (kernel, build/: all projects, HIL tests and logs)"
	@$(ECHO) "   test-drvset         build and check drvset partitions with test kernel (no hardware needed)"
	@$(ECHO) "   workspace-sync      synchronize project with workspace (utils/workspace_sync.toml, options SYNC_OPTS=-n ...)"
	@$(ECHO) ""
	@$(ECHO) "Targets of a project: make <target> when it has the name of the project (build-dryer-hmi-app),"
	@$(ECHO) "otherwise make <verb>-<project>[-<rest>] (build-app of example: build-example-app) or"
	@$(ECHO) "make PROJECT=<project> <target>"
	@$(ECHO) "Projects: $(or $(WS_PROJECTS),$(PROJECT))"
	@$(ECHO) ""
endef

.PHONY : help-workspace
help-workspace :
	$(ws_help)

.PHONY : help
help ::
ifeq ($(WS_HELP_PART),)
	$(ws_help)
endif
	@$(ECHO) "================================================================================"
	@$(ECHO) "Project $(PROJECT) ($(PROJECT_DIR), output $(TARGET_DIR_NAME))"
	@$(ECHO) "================================================================================"

.PHONY : _build_prepare
_build_prepare :
	@$(MKDIR) $(TARGET_DIR_NAME)

.PHONY : clean
clean ::
	@$(call clean_kernel)
	@$(REMOVE) build/*

.PHONY : workspace-sync
workspace-sync :
	@$(WORKSPACE_SYNC) $(SYNC_OPTS)

.PHONY : test-drvset
test-drvset :
	@PROJECT_DIR=$(PROJECT_DIR) $(SHELL) tools/drvset/test/test.sh
