# Targets of tests in the POSIX simulator for GNU make (projects/example/target_test_sim.mk)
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
# Tests of the system in the POSIX simulator (tools/simtest.py): the simulator is built with the
# test appset sim-env/testappset (added to SIM_APPSETS) and drvset partition $(SIM_DRVSET_DIR).
# Needs targets of the simulator (target_sim.mk). Included by project.mk of the project after
# tools/workspace.mk.
# This file belongs to the project and can be edited freely (a new project copies it from the
# reference project example), the logic shared by projects is in the macros of tools/workspace.mk.
####################################################################################################
ifndef TARGET_SIM_MK
$(error target_test_sim.mk needs targets of the simulator: include target_sim.mk before)
endif

####################################################################################################
# targets
####################################################################################################
help ::
	@$(ECHO) "Tests in POSIX simulator:"
	@$(ECHO) "   test-sim            build and test system in POSIX simulator (options: SIMTEST_OPTS=...),"
	@$(ECHO) "                       sim-env/testappset is added to SIM_APPSETS; APPSET_MODE=1: appset linked"
	@$(ECHO) "                       with kernel (__OS_APPSET_MODE__ of the kernel configuration is overridden)"
	@$(ECHO) "   test-sim-mini       build and test single application mode (APPSET_MODE=2) in POSIX simulator:"
	@$(ECHO) "                       program $(SIM_MINI_APPSET_DIR)/programs/minitest, $(TARGET_DIR_NAME)/sim-mini"
	@$(ECHO) "   test-sim-inethw     build and test TCP/IP stack based on hardware sockets (instead of lwIP) in"
	@$(ECHO) "                       POSIX simulator: tests sim-env/inethw, $(TARGET_DIR_NAME)/sim-inethw"
	@$(ECHO) ""

# appset of the single application mode test (one program: minitest)
SIM_MINI_APPSET_DIR ?= $(PROJECT_DIR)/appset/mini

# stack depth of programs in test-sim (__PROGRAMS_STACK_LIST__ of appset configurations is
# overridden): values of the simulator configuration and program stacktest of the test appset
SIM_TEST_STACK_LIST ?= $(strip $(shell sed -n 's/^__PROGRAMS_STACK_LIST__="\(.*\)"/\1/p' \
                       $(call config_dir,$(SIM_APPSET_CONFIG))/programs/programs_flags.h) stacktest=-50%)

# the simulator is built by make called again (the test appset added to SIM_APPSETS, appset rules
# are created when the Makefile is read)
.PHONY : test-sim
test-sim :
	@$(MAKE) --no-print-directory -f $(THIS_MAKEFILE) build-sim build-sim-drvset \
	         SIM_APPSETS="$(strip $(SIM_APPSETS) sim-env/testappset)" \
	         __PROGRAMS_STACK_LIST__="$(SIM_TEST_STACK_LIST)"
	@$(call check_drvset, $(SIM_DRVSET_DIR), $(SIM_KERNEL_CONFIG), $(SIM_DRVSET_CONFIG), sim-drvset, $(TARGET_DIR_NAME)/dnx-sim)
	@$(PYTHON3) tools/simtest.py --sim $(TARGET_DIR_NAME)/dnx-sim --rom $(TARGET_DIR_NAME)/$(SIM_ROMFS_CONFIG).bin\
	 --drvset $(TARGET_DIR_NAME)/sim-drvset.bin --log $(TARGET_DIR_NAME)/simtest.log $(SIMTEST_OPTS)

# single application mode (__OS_APPSET_MODE__ 2 by APPSET_MODE): the simulator is built in
# $(TARGET_DIR_NAME)/sim-mini (environment variable, not passed to makes of tools as a command line
# variable) with the appset $(SIM_MINI_APPSET_DIR), minitest prints results to the
# simulator terminal and finishes by exit(), which restarts the system (the program is started again)
.PHONY : test-sim-mini
test-sim-mini :
	@TARGET_DIR_NAME=$(TARGET_DIR_NAME)/sim-mini $(MAKE) --no-print-directory -f $(THIS_MAKEFILE) build-sim \
	         APPSET_MODE=2 SIM_APPSETS= SIM_APPSET_DIR=$(SIM_MINI_APPSET_DIR)
	@log=$(TARGET_DIR_NAME)/sim-mini/minitest.log; \
	 timeout 15 $(TARGET_DIR_NAME)/sim-mini/dnx-sim </dev/null >$$log 2>&1; \
	 $(GREP) -a 'MINITEST' $$log | head -12; \
	 starts=$$($(GREP) -ac 'MINITEST: start' $$log); \
	 if $(GREP) -aq 'MINITEST: PASS' $$log && ! $(GREP) -aq 'FAILED' $$log && [ "$$starts" -ge 2 ]; then \
	   $(ECHO) "test-sim-mini: PASS (program started $$starts times: exit restarts system)"; \
	 else $(ECHO) "test-sim-mini: FAILED (log: $$log)"; exit 1; fi

# TCP/IP stack based on hardware sockets (kernel net/inethw) instead of lwIP: the simulator is built
# in $(TARGET_DIR_NAME)/sim-inethw with flags of the kernel configuration changed by KERNEL_FLAGS
# (configuration files are not modified), network /dev/eth is the driver HOSTNET (sockets of the host)
SIM_INETHW_FLAGS = __ENABLE_TCPIP_HW_SOCKETS__=_YES_ __ENABLE_HOSTNET__=_YES_ __ENABLE_WIREGUARD__=_NO_

.PHONY : test-sim-inethw
test-sim-inethw :
	@TARGET_DIR_NAME=$(TARGET_DIR_NAME)/sim-inethw $(MAKE) --no-print-directory -f $(THIS_MAKEFILE) build-sim \
	         KERNEL_FLAGS="$(SIM_INETHW_FLAGS)" SIM_APPSETS="$(strip $(SIM_APPSETS) sim-env/testappset)"
	@$(PYTHON3) tools/simtest.py --sim $(TARGET_DIR_NAME)/sim-inethw/dnx-sim\
	 --rom $(TARGET_DIR_NAME)/sim-inethw/$(SIM_ROMFS_CONFIG).bin --drvset none --no-dnx --suite sim-env/inethw\
	 --log $(TARGET_DIR_NAME)/simtest-inethw.log $(SIMTEST_OPTS)
