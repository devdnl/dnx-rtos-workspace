# Targets of the bootloader for GNU make (projects/example/target_btl.mk)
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
# Targets of the bootloader: kernel $(CONFIG_ROOT)/$(BTL_KERNEL_CONFIG), appset
# $(BTL_APPSET_DIR) with configuration $(BTL_APPSET_CONFIG). When targets of the application are
# included before this file (target_app.mk), targets of both are defined (build-all, install).
# Included by project.mk of the project after tools/workspace.mk.
# This file belongs to the project and can be edited freely (a new project copies it from the
# reference project example), the logic shared by projects is in the macros of tools/workspace.mk.
####################################################################################################
TARGET_BTL_MK := 1

#---------------------------------------------------------------------------------------------------
# SETTINGS (defaults, set in project.mk before include)
#---------------------------------------------------------------------------------------------------
# directory of the bootloader appset
BTL_APPSET_DIR ?= $(PROJECT_DIR)/appset/btl

# configuration names of the bootloader ($(CONFIG_ROOT)/<name>), also names of outputs in
# $(TARGET_DIR_NAME) (<name>.hex, <name>.bin, ...)
BTL_KERNEL_CONFIG ?= btl-kernel
BTL_APPSET_CONFIG ?= btl-appset

####################################################################################################
# targets
####################################################################################################
help ::
	@$(ECHO) "Bootloader targets:"
	@$(ECHO) "   build-btl           build bootloader (kernel + appset)"
	@$(ECHO) "   build-btl-kernel    build bootloader's kernel"
	@$(ECHO) "   build-btl-appset    build bootloader's appset"
	@$(ECHO) "   clean-btl-appset    clean bootloader's appset"
	@$(ECHO) "   install-btl         install (flash) bootloader"
	@$(ECHO) "   config-btl-kernel   bootloader kernel configuration"
	@$(ECHO) "   config-btl-appset   bootloader appset configuration"
	@$(ECHO) "   edit-btl-appset     add/remove programs and libraries of bootloader's appset"
ifdef TARGET_APP_MK
	@$(ECHO) "   build-all           build application with bootloader in single hex file"
	@$(ECHO) "   install             install (flash) bootloader and application"
endif
	@$(ECHO) ""

.PHONY : build-btl
build-btl : _build_prepare build-btl-kernel build-btl-appset
	@$(call licenses_report, $(PROJECT)_btl, $(PROJECT) bootloader, \
	        $(TARGET_DIR_NAME)/$(BTL_KERNEL_CONFIG).files $(TARGET_DIR_NAME)/$(BTL_APPSET_CONFIG).files, $(BTL_APPSET_DIR))
	@$(call merge_hex, $(PROJECT)_btl.hex, $(BTL_KERNEL_CONFIG).hex $(call appset_part, $(BTL_KERNEL_CONFIG), $(BTL_APPSET_CONFIG).hex))
	@$(OBJCOPY) --input-target=ihex --output-target=binary $(TARGET_DIR_NAME)/$(PROJECT)_btl.hex $(TARGET_DIR_NAME)/$(PROJECT)_btl.bin
	@$(call dist_files, btl, , $(PROJECT)_btl.bin:btl.bin)
	@$(MD5SUM) -b $(TARGET_DIR_NAME)/btl-dist/btl.bin | head -c 32 > $(TARGET_DIR_NAME)/btl-dist/btl.md5
	@$(call dist_pack, btl)

.PHONY : build-btl-kernel
build-btl-kernel : _build_prepare
	@$(call clean_kernel)
	@$(call build_kernel, $(BTL_KERNEL_CONFIG), $(BTL_APPSET_DIR), $(BTL_APPSET_CONFIG), $(APPSET_BOARD), $(APPSET_OPTS))

.PHONY : build-btl-appset
build-btl-appset : _build_prepare
	@$(call build_appset, $(BTL_APPSET_DIR), $(BTL_APPSET_CONFIG), $(APPSET_BOARD), $(APPSET_OPTS), $(BTL_KERNEL_CONFIG))

.PHONY : clean-btl-appset
clean-btl-appset : _build_prepare
	@$(call clean_appset, $(BTL_APPSET_CONFIG))

.PHONY : install-btl
install-btl :
	@$(call install_hex, $(PROJECT)_btl.hex)

.PHONY : config-btl-kernel
config-btl-kernel :
	@$(call config_kernel, $(BTL_KERNEL_CONFIG))

.PHONY : config-btl-appset
config-btl-appset :
	@$(call config_appset, $(BTL_APPSET_CONFIG))

.PHONY : edit-btl-appset
edit-btl-appset :
	@$(call edit_appset, $(BTL_APPSET_DIR))

# application with bootloader (targets of the application: target_app.mk)
ifdef TARGET_APP_MK
.PHONY : build-all
build-all : _build_prepare build-btl build-app
	@$(call merge_hex, $(PROJECT)_btl_app.hex, $(PROJECT)_btl.hex $(PROJECT)_app.hex)

.PHONY : install
install :
	@$(call install_hex, $(PROJECT)_btl_app.hex)
endif
