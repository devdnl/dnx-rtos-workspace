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

# targets of a project: read from the database of make of the project (recipes are not executed;
# WS_TARGETS_QUERY: make of the project read here, GNU make 4.4 passes variables of the command line
# to the environment of $(shell)), cached in WS_TARGETS_<project>
ws_query   = $(shell env -u MAKEFLAGS -u MFLAGS -u MAKELEVEL -u __BASH_MAKE_COMPLETION__ \
               WS_TARGETS_QUERY=1 PROJECT=$(1) PROJECT_DIR=projects/$(1) \
               $(MAKE) -npq --no-print-directory -f Makefile .DEFAULT 2>/dev/null | \
               awk '/^. Not a target/ {skip = 1; next} \
                    /^[a-zA-Z0-9][a-zA-Z0-9_.+-]*:([^=]|$$)/ {if (!skip) {sub(/:.*/, ""); print}} \
                    {skip = 0}')
ws_targets = $(if $(filter undefined,$(origin WS_TARGETS_$(1))),$(eval WS_TARGETS_$(1) := $(call ws_query,$(1))))$(WS_TARGETS_$(1))

# target of the project for a target with a project: the target itself when the project defines it
# (e.g. build-dryer-hmi-app of the project dryer), otherwise without the name of the project
# (build-example-app: build-app of the project example)
ws_goal    = $(if $(filter $(1),$(call ws_targets,$(call ws_project,$(1)))),$(1),$(call ws_target,$(1)))

# (WS_PROJECT_MAKE: make of a project started for a target with a project, the target is a target of
# the project, e.g. build-dryer-hmi-app of the project dryer)
WS_PROJECT_GOALS := $(if $(WS_PROJECT_MAKE),,$(strip $(foreach g,$(MAKECMDGOALS),$(if $(call ws_project,$(g)),$(g)))))

ifneq ($(WS_PROJECT_GOALS),)
#---------------------------------------------------------------------------------------------------
# targets with a project: each one runs make of its project; targets without a project given with
# targets of one project are targets of this project (make clean build-dryer: make of the project
# dryer with the targets clean and build-dryer, in the given order)
#---------------------------------------------------------------------------------------------------
WS_OTHER_GOALS   := $(filter-out $(WS_PROJECT_GOALS),$(MAKECMDGOALS))
WS_GOAL_PROJECTS := $(sort $(foreach g,$(WS_PROJECT_GOALS),$(call ws_project,$(g))))

.NOTPARALLEL :
.PHONY : $(MAKECMDGOALS)

ifneq ($(WS_OTHER_GOALS),)
ifneq ($(words $(WS_GOAL_PROJECTS)),1)
$(error targets without a project ($(WS_OTHER_GOALS)) with targets of several projects ($(WS_GOAL_PROJECTS)): use PROJECT=<name>)
endif

# one make of the project with all targets (the first target runs it, the others have nothing to do)
$(firstword $(MAKECMDGOALS)) :
	@WS_PROJECT_MAKE=1 PROJECT=$(WS_GOAL_PROJECTS) PROJECT_DIR=projects/$(WS_GOAL_PROJECTS) \
	 $(MAKE) --no-print-directory $(foreach g,$(MAKECMDGOALS),$(if $(filter $(g),$(WS_PROJECT_GOALS)),$(call ws_goal,$(g)),$(g)))

$(wordlist 2,$(words $(MAKECMDGOALS)),$(MAKECMDGOALS)) : $(firstword $(MAKECMDGOALS))
	@:
else
define ws_project_goal
$(1) :
	@WS_PROJECT_MAKE=1 PROJECT=$(call ws_project,$(1)) PROJECT_DIR=projects/$(call ws_project,$(1)) \
	 $$(MAKE) --no-print-directory $(call ws_goal,$(1))
endef

$(foreach g,$(WS_PROJECT_GOALS),$(eval $(call ws_project_goal,$(g))))
endif

else ifeq ($(strip $(MAKECMDGOALS))-$(origin PROJECT),help-undefined)
#---------------------------------------------------------------------------------------------------
# help of all projects (project not selected): help of the workspace, then help of each project
#---------------------------------------------------------------------------------------------------
.PHONY : help
help :
	@PROJECT=$(firstword $(WS_PROJECTS)) PROJECT_DIR=projects/$(firstword $(WS_PROJECTS)) \
	 $(MAKE) --no-print-directory help-workspace
	@set -e; for p in $(WS_PROJECTS); do \
	    PROJECT=$$p PROJECT_DIR=projects/$$p WS_HELP_PART=1 $(MAKE) --no-print-directory help; \
	 done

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

#---------------------------------------------------------------------------------------------------
# targets of all projects with their names, for completion of targets (bash-completion reads the
# database of "make -npq", other shells, e.g. zsh, read the makefiles and their includes): file
# $(WS_TARGETS_MK) with a rule without recipe for each target, generated from the targets of the
# projects (read from make of each project, not executed) when it is missing and remade when a
# makefile of the projects or of the workspace is changed
#---------------------------------------------------------------------------------------------------
ifeq ($(WS_TARGETS_QUERY),)
WS_TARGETS_MK = build/make-targets.mk

# target of a project with the name of the project: unchanged when it already has the name of the
# project (build-dryer-hmi-app of the project dryer), otherwise build-app -> build-example-app
# (internal targets with "_" and targets of the workspace are not offered)
ws_prefixed = $(foreach t,$(filter-out help-workspace workspace-sync test-drvset,$(call ws_targets,$(1))),\
                $(if $(findstring _,$(t)),,$(if $(filter $(1),$(call ws_project,$(t))),$(t),\
                $(call ws_verb,$(t))-$(1)$(patsubst $(call ws_verb,$(t))%,%,$(t)))))

ws_all_targets = $(sort $(foreach p,$(WS_PROJECTS),$(call ws_prefixed,$(p))))
ws_targets_mk  = mkdir -p $(dir $(WS_TARGETS_MK)) && \
                 $(if $(ws_all_targets),printf '%s :\n' $(ws_all_targets),true) > $(WS_TARGETS_MK)

ifeq ($(wildcard $(WS_TARGETS_MK)),)
$(shell $(ws_targets_mk))
endif

$(WS_TARGETS_MK) : Makefile $(wildcard projects/*/*.mk projects/*/*/*.mk tools/*.mk utils/*.mk)
	@$(ws_targets_mk)

# clean of the workspace removes build/: the file is created again for completion (the target of
# a project is run by make of the project, not here)
ifeq ($(WS_PROJECT_GOALS),)
clean ::
	@$(ws_targets_mk)
endif

include $(WS_TARGETS_MK)
endif
