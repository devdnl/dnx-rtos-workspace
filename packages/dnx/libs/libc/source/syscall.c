/*==============================================================================
File    syscall.c

Author  Daniel Zorychta

Brief   Syscall handling.

        MIT License

        Copyright (C) 2025 Daniel Zorychta <daniel.zorychta@gmail.com>

        Permission is hereby granted, free of charge, to any person obtaining
        a copy of this software and associated documentation files (the
        "Software"), to deal in the Software without restriction, including
        without limitation the rights to use, copy, modify, merge, publish,
        distribute, sublicense, and/or sell copies of the Software, and to
        permit persons to whom the Software is furnished to do so, subject to
        the following conditions:

        The above copyright notice and this permission notice shall be included
        in all copies or substantial portions of the Software.

        THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
        OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
        FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
        THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR
        OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
        ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
        OTHER DEALINGS IN THE SOFTWARE.

==============================================================================*/

/*==============================================================================
  Include files
==============================================================================*/
#include <stddef.h>
#include <stdarg.h>
#include "syscall.h"
#include "common.h"

/*==============================================================================
  Local macros
==============================================================================*/
/*
 * Syscall entry address is stored in the kernel vector table, entry 255
 * (kernel/kvectors.h: _KVECTOR_SYSCALL). __LIBC_DNX_RTOS_ADDRESS__ is the kernel
 * vector table address.
 */
#define KVECTOR_SYSCALL 255
#if (__LIBC_DNX_RTOS_ADDRESS__ == 0) || defined(__LIBC_APPSET_LINKED__)
/*
 * Kernel address 0 means that appset is linked with kernel (POSIX simulator),
 * __LIBC_APPSET_LINKED__ is defined by the appset build in appset modes 1 and 2
 * of the kernel (__OS_APPSET_MODE__). Syscall entry is resolved by linker.
 */
extern int _dnx_syscall(_libc_syscall_t, va_list);
#define dnx_syscall _dnx_syscall
#else
#define dnx_syscall (*(const syscall_func *)(__LIBC_DNX_RTOS_ADDRESS__ + 4 * KVECTOR_SYSCALL))
#endif

/*==============================================================================
  Local object types
==============================================================================*/
typedef int (*syscall_func)(_libc_syscall_t, va_list);

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local objects
==============================================================================*/

/*==============================================================================
  Exported objects
==============================================================================*/

/*==============================================================================
  External objects
==============================================================================*/

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  Syscall function.
 *
 * @param  syscall      syscall number
 * @param  ...          additional arguments
 *
 * @return Operation status (errno).
 */
//==============================================================================
int(_libc_syscall)(_libc_syscall_t syscall, ...)
{
        va_list args;
        va_start(args, syscall);
        int err = dnx_syscall(syscall, args);
        va_end(args);
        return err;
}

/*==============================================================================
  End of file
==============================================================================*/
