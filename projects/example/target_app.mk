# Targets of the application for GNU make (projects/example/target_app.mk)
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
# Targets of the application: kernel $(CONFIG_ROOT)/$(APP_KERNEL_CONFIG), appset
# $(APP_APPSET_DIR) with configuration $(APP_APPSET_CONFIG), romfs $(APP_ROMFS_DIR) with
# configuration $(APP_ROMFS_CONFIG), update package from $(APP_DIST_DIR) and drvset partition
# $(DRVSET_DIR). Included by project.mk of the project after tools/workspace.mk.
# This file belongs to the project and can be edited freely (a new project copies it from the
# reference project example), the logic shared by projects is in the macros of tools/workspace.mk.
####################################################################################################
TARGET_APP_MK := 1

#---------------------------------------------------------------------------------------------------
# SETTINGS (defaults, set in project.mk before include)
#---------------------------------------------------------------------------------------------------
# directories of the application appset, romfs image and files of the update package
APP_APPSET_DIR ?= $(PROJECT_DIR)/appset/app
APP_ROMFS_DIR  ?= $(PROJECT_DIR)/romfs/app
APP_DIST_DIR   ?= $(PROJECT_DIR)/dist

# configuration names of the application ($(CONFIG_ROOT)/<name>), also names of outputs in
# $(TARGET_DIR_NAME) (<name>.hex, <name>.bin, ...)
APP_KERNEL_CONFIG ?= app-kernel
APP_APPSET_CONFIG ?= app-appset
APP_ROMFS_CONFIG  ?= app-romfs
APP_DRVSET_CONFIG ?= app-drvset

# drvset partition (drivers built separately from the kernel, tools/drvset): directory with
# Makefile.in of drivers, built with the application kernel configuration ($(APP_KERNEL_CONFIG))
# and configuration of drvset modules ($(APP_DRVSET_CONFIG), optional)
DRVSET_DIR     ?= $(PROJECT_DIR)/drvset

####################################################################################################
# targets
####################################################################################################
help ::
	@$(ECHO) "Application targets:"
	@$(ECHO) "   build-app           build application (kernel + appset + romfs)"
	@$(ECHO) "   build-app-kernel    build application's kernel"
	@$(ECHO) "   build-app-appset    build application's appset"
	@$(ECHO) "   build-app-romfs     build application's romfs"
	@$(ECHO) "   build-app-drvset    build drvset partition of application kernel (DRVSET_DIR=...)"
	@$(ECHO) "   clean-app-appset    clean application's appset"
	@$(ECHO) "   install-app         install (flash) application"
	@$(ECHO) "   install-app-kernel  install (flash) application kernel"
	@$(ECHO) "   install-app-appset  install (flash) application appset"
	@$(ECHO) "   install-app-romfs   install (flash) application romfs"
	@$(ECHO) "   config-app-kernel   application kernel configuration"
	@$(ECHO) "   config-app-appset   application appset configuration"
	@$(ECHO) "   config-app-romfs    application romfs configuration"
	@$(ECHO) "   config-app-drvset   application drvset modules configuration"
	@$(ECHO) "   edit-app-appset     add/remove programs and libraries of application's appset"
	@$(ECHO) "   initcheck-app       check start configuration of initsys (tools/initcheck.py)"
	@$(ECHO) "   appset-rungens      run generators of application's appset"
	@$(ECHO) ""

.PHONY : build-app
build-app : _build_prepare build-app-romfs build-app-kernel build-app-appset
	@$(call licenses_report, $(PROJECT)_app, $(PROJECT) application, \
	        $(TARGET_DIR_NAME)/$(APP_KERNEL_CONFIG).files $(TARGET_DIR_NAME)/$(APP_APPSET_CONFIG).files, $(APP_APPSET_DIR))
	@$(call merge_hex, $(PROJECT)_app.hex, $(APP_KERNEL_CONFIG).hex \
	        $(call appset_part, $(APP_KERNEL_CONFIG), $(APP_APPSET_CONFIG).hex) $(APP_ROMFS_CONFIG).hex)
	@$(call dist_files, app, $(APP_DIST_DIR), $(APP_KERNEL_CONFIG).bin:app-kernel.bin \
	        $(call appset_part, $(APP_KERNEL_CONFIG), $(APP_APPSET_CONFIG).bin:app-appset.bin) \
	        $(APP_ROMFS_CONFIG).bin:app-romfs.bin)
	@$(call dist_pack, app)
	@$(ECHO) "Target app built successfully."

.PHONY : build-app-kernel
build-app-kernel : _build_prepare
	@$(call clean_kernel)
	@$(call build_kernel, $(APP_KERNEL_CONFIG), $(APP_APPSET_DIR), $(APP_APPSET_CONFIG), $(APPSET_BOARD), $(APPSET_OPTS))

.PHONY : build-app-appset
build-app-appset : _build_prepare
	@$(call build_appset, $(APP_APPSET_DIR), $(APP_APPSET_CONFIG), $(APPSET_BOARD), $(APPSET_OPTS), $(APP_KERNEL_CONFIG))

.PHONY : build-app-drvset
build-app-drvset : _build_prepare
	@$(call build_drvset, $(DRVSET_DIR), $(APP_KERNEL_CONFIG), $(APP_DRVSET_CONFIG), app-drvset)
	@$(if $(wildcard $(TARGET_DIR_NAME)/$(APP_KERNEL_CONFIG).elf),$(call check_drvset, $(DRVSET_DIR), \
	        $(APP_KERNEL_CONFIG), $(APP_DRVSET_CONFIG), app-drvset, $(TARGET_DIR_NAME)/$(APP_KERNEL_CONFIG).elf))

.PHONY : build-app-romfs
build-app-romfs : _build_prepare
	@$(call build_romfs, $(APP_ROMFS_DIR), $(APP_ROMFS_CONFIG))

.PHONY : clean-app-appset
clean-app-appset : _build_prepare
	@$(call clean_appset, $(APP_APPSET_CONFIG))

.PHONY : install-app
install-app :
	@$(call install_hex, $(PROJECT)_app.hex)

.PHONY : install-app-kernel
install-app-kernel :
	@$(call install_hex, $(APP_KERNEL_CONFIG).hex)

.PHONY : install-app-appset
install-app-appset :
	@$(call appset_part_check, $(APP_KERNEL_CONFIG))
	@$(call install_hex, $(APP_APPSET_CONFIG).hex)

.PHONY : install-app-romfs
install-app-romfs :
	@$(call install_hex, $(APP_ROMFS_CONFIG).hex)

.PHONY : config-app-kernel
config-app-kernel :
	@$(call config_kernel, $(APP_KERNEL_CONFIG))

.PHONY : config-app-appset
config-app-appset :
	@$(call config_appset, $(APP_APPSET_CONFIG))

.PHONY : edit-app-appset
edit-app-appset :
	@$(call edit_appset, $(APP_APPSET_DIR))

.PHONY : config-app-romfs
config-app-romfs :
	@$(call config_romfs, $(APP_ROMFS_CONFIG))

.PHONY : config-app-drvset
config-app-drvset :
	@$(call config_drvset, $(APP_DRVSET_CONFIG))

.PHONY : initcheck-app
initcheck-app :
	@$(call initcheck, $(APP_KERNEL_CONFIG), $(APP_APPSET_DIR), $(APP_ROMFS_DIR))

.PHONY : appset-rungens
appset-rungens :
	@$(MAKE) -C $(APPSET_BASE) -s -j 1 -fMakefile rungens APPSET_DIR=$(APP_APPSET_DIR) CONFIG_DIR=$(call config_dir,$(APP_APPSET_CONFIG))
