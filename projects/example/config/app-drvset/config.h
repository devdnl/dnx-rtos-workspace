#/*=============================================================================
# @file   config.h
#
# @author Daniel Zorychta
#
# @brief  Configuration of drvset modules.
#         Hybrid file: included both by Make and CC.
#
#         MIT License
#
#         Copyright (C) 2026 Daniel Zorychta <daniel.zorychta@gmail.com>
#
#         Permission is hereby granted, free of charge, to any person obtaining
#         a copy of this software and associated documentation files (the
#         "Software"), to deal in the Software without restriction, including
#         without limitation the rights to use, copy, modify, merge, publish,
#         distribute, sublicense, and/or sell copies of the Software, and to
#         permit persons to whom the Software is furnished to do so, subject to
#         the following conditions:
#
#         The above copyright notice and this permission notice shall be included
#         in all copies or substantial portions of the Software.
#
#         THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
#         OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
#         FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
#         THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR
#         OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
#         ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
#         OTHER DEALINGS IN THE SOFTWARE.
#
#=============================================================================*/

#/*
#* NOTE: All flags defined as: __FLAG_NAME__ (with doubled underscore as suffix
#*       and prefix) are exported to the single configuration file
#*       (by using Configtool) when entire project configuration is exported.
#*       All other flag definitions and statements are ignored.
#*/

#// Included by the drvset build (tools/drvset, DRVSET_CONFIG_DIR) after config.h of the kernel:
#// _NO_ and _YES_ are defined there, flags of the kernel are visible too.

#ifndef _DRVSET_CONFIG_H_
#define _DRVSET_CONFIG_H_

#// include all configuration flags
#include "./counter_flags.h"
#/* include all configuration flags in Makefile
include $(DRVSET_CONFIG_DIR)/counter_flags.h
#*/

#/*--
# this:SetKeyRegExp("__.*__")
# this:SetTitle("Home", "Drvset modules configuration menu.")
#
# this:AddExtraWidget("Submenu", "HL_COUNTER", "COUNTER", "counter_flags.h")
#++*/

#endif /* _DRVSET_CONFIG_H_ */
#/*=============================================================================
#  End of file
#=============================================================================*/
