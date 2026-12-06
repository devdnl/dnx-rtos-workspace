# Makefile for GNU make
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
# Makefile of the project "hil": tests on real boards (tools/hiltest.py, README.md of this
# directory). Configuration of the system is not stored in the project: tools/bsp_import.sh imports
# the BSP file of the board (bsp/<board>.bsp) to config/ of the project before the build (build
# command of <board>.ini), e.g.:
#
#     tools/bsp_import.sh projects/hil/bsp/stm32h747i-disc1.bsp && make PROJECT=hil build-app
#
# Paths are relative to the workspace.
####################################################################################################

#---------------------------------------------------------------------------------------------------
# SETTINGS (other settings and their defaults: tools/workspace.mk, tools/target_*.mk)
#---------------------------------------------------------------------------------------------------
TOOLCHAIN = arm-none-eabi-

# board name and options of the project passed to appsets (BOARD_NAME, PROJECT_OPTS)
APPSET_BOARD = boardname
APPSET_OPTS = proj_opts

# directories of the project: appset and romfs of the tests (the update package of the example)
APP_APPSET_DIR = $(PROJECT_DIR)/appset/app
APP_ROMFS_DIR  = $(PROJECT_DIR)/romfs/app
APP_DIST_DIR   = projects/example/dist

#---------------------------------------------------------------------------------------------------
# CORE OF THE WORKSPACE AND TARGETS
#---------------------------------------------------------------------------------------------------
include tools/workspace.mk
include tools/target_app.mk
