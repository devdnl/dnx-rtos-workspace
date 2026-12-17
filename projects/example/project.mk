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
# Makefile of the project "example" (projects/example/project.mk), included by the Makefile of the
# workspace (make PROJECT=example ...; PROJECT_DIR is the directory of this file). The project sets
# its settings, includes the core of the workspace (tools/workspace.mk: macros, help, clean,
# test-drvset, updated with the workspace) and its targets: application (target_app.mk),
# bootloader (target_btl.mk), POSIX simulator (target_sim.mk) and tests in the simulator
# (target_test_sim.mk). This file and the target_*.mk files belong to the project and are the
# reference for new projects: copy the files which are needed (target_test_sim.mk needs
# target_sim.mk) and edit them, targets are defined by the macros of tools/workspace.mk (see
# README.md). Paths are relative to the workspace.
####################################################################################################

#---------------------------------------------------------------------------------------------------
# SETTINGS (other settings and their defaults: tools/workspace.mk, target_*.mk)
#---------------------------------------------------------------------------------------------------
TOOLCHAIN = arm-none-eabi-

# board name and options of the project passed to appsets (BOARD_NAME, PROJECT_OPTS)
APPSET_BOARD = boardname
APPSET_OPTS = proj_opts

# definitions of the project in defs.h of all appsets, board and simulator (NAME or NAME=VALUE)
APPSET_DEFS =

# directories of the project (defaults of target_*.mk): appsets, romfs, update package;
# configurations of partitions are in $(PROJECT_DIR)/config (CONFIG_ROOT)
APP_APPSET_DIR = $(PROJECT_DIR)/appset/app
APP_ROMFS_DIR  = $(PROJECT_DIR)/romfs/app
APP_DIST_DIR   = $(PROJECT_DIR)/dist
BTL_APPSET_DIR = $(PROJECT_DIR)/appset/btl

# POSIX simulator: appset and romfs of the simulator system
SIM_APPSET_DIR = $(PROJECT_DIR)/appset/app
SIM_ROMFS_DIR  = $(PROJECT_DIR)/romfs/app

# drvset partition (drivers built separately from the kernel, tools/drvset): directory with
# Makefile.in of drivers, built with the application kernel configuration (config/app-kernel)
DRVSET_DIR ?= $(PROJECT_DIR)/drvset

#---------------------------------------------------------------------------------------------------
# CORE OF THE WORKSPACE AND TARGETS OF THE PROJECT
#---------------------------------------------------------------------------------------------------
include tools/workspace.mk
include $(PROJECT_DIR)/target_app.mk
include $(PROJECT_DIR)/target_btl.mk
include $(PROJECT_DIR)/target_sim.mk
include $(PROJECT_DIR)/target_test_sim.mk

####################################################################################################
# own targets of the project (help of the project: "help ::" rules)
####################################################################################################
