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
# Makefile of the workspace: selects the project and includes its Makefile projects/<name>/project.mk
# (settings, the core of the workspace tools/workspace.mk and targets of the project). This file
# belongs to the workspace and is updated with it, do not edit it. The project is selected by
# PROJECT (command line or environment, default: example) or by the name of the project in the
# target: <verb>-<project>[-<rest>]
# runs the target <verb>[-<rest>] of the project, e.g. these lines are the same:
#
#     make PROJECT=hil build-app
#     make build-hil-app
#
#     make build-example-app-appset      # make PROJECT=example build-app-appset
#     make config-example-sim-kernel     # make PROJECT=example config-sim-kernel
#     make clean-hil                     # make PROJECT=hil clean
#
# The name of the project can contain "-" (build-dryer-hmi-app, the longest matching name of the
# project is used: project dryer-hmi before dryer). A target is not a target with a
# project when its second part is not a project name (make build-app builds the project PROJECT),
# so names of projects shall differ from the target words of projects (e.g. no project "app" or
# "sim"). Targets of several projects can be given at once, they are built one after another
# (make build-controller-app build-thermometer-app). Without a project in the target:
#
#     make build-app                     # project PROJECT (default example)
#
# Directory of a project (PROJECT_DIR, default projects/<PROJECT>):
#
#     project.mk     Makefile of the project
#     config/        configurations of partitions: <name>-kernel, <name>-appset, <name>-romfs
#     appset/<name>/ appsets (programs/, libs/)
#     romfs/<name>/  files of ROMFS images
#     dist/          files of the update package
#     bsp/           BSP files of the project (keys config/<name>/...)
#
# Outputs of the project: build/<PROJECT>/ (TARGET_DIR_NAME).
####################################################################################################

# PROJECT and PROJECT_DIR are passed to sub-makes in the environment, not as variables of the command
# line: other Makefiles have own variables of these names (PROJECT of the kernel Makefile is the
# name of its image) and variables of the command line would override them
MAKEOVERRIDES := $(filter-out PROJECT=% PROJECT_DIR=%,$(MAKEOVERRIDES))

# projects of the workspace
WS_PROJECTS := $(notdir $(patsubst %/project.mk,%,$(wildcard projects/*/project.mk)))

# target with a project <verb>-<project>[-<rest>]: verb, project (empty if none) and target of the
# project <verb>[-<rest>]
ws_verb    = $(firstword $(subst -, ,$(1)))
ws_tail    = $(patsubst $(call ws_verb,$(1))-%,%,$(1))
ws_cands   = $(foreach p,$(WS_PROJECTS),$(if $(filter $(p) $(p)-%,$(call ws_tail,$(1))),$(p)))
ws_longest = $(strip $(foreach p,$(1),$(if $(filter $(p)-%,$(1)),,$(p))))
ws_project = $(call ws_longest,$(call ws_cands,$(1)))
ws_target  = $(call ws_verb,$(1))$(patsubst $(call ws_project,$(1))%,%,$(call ws_tail,$(1)))

WS_PROJECT_GOALS := $(strip $(foreach g,$(MAKECMDGOALS),$(if $(call ws_project,$(g)),$(g))))

ifneq ($(WS_PROJECT_GOALS),)
#---------------------------------------------------------------------------------------------------
# targets with a project: each one runs make of its project
#---------------------------------------------------------------------------------------------------
ifneq ($(filter-out $(WS_PROJECT_GOALS),$(MAKECMDGOALS)),)
$(error do not mix targets with a project ($(WS_PROJECT_GOALS)) and without it ($(filter-out $(WS_PROJECT_GOALS),$(MAKECMDGOALS))))
endif

.NOTPARALLEL :
.PHONY : $(WS_PROJECT_GOALS)

define ws_project_goal
$(1) :
	@PROJECT=$(call ws_project,$(1)) PROJECT_DIR=projects/$(call ws_project,$(1)) $$(MAKE) --no-print-directory $(call ws_target,$(1))
endef

$(foreach g,$(WS_PROJECT_GOALS),$(eval $(call ws_project_goal,$(g))))

else
#---------------------------------------------------------------------------------------------------
# project PROJECT
#---------------------------------------------------------------------------------------------------
PROJECT     ?= example
PROJECT_DIR ?= projects/$(PROJECT)
export PROJECT PROJECT_DIR

ifeq ($(wildcard $(PROJECT_DIR)/project.mk),)
$(error project not found: $(PROJECT_DIR)/project.mk (projects: $(WS_PROJECTS)))
endif

include $(PROJECT_DIR)/project.mk
endif
