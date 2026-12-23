/*==============================================================================
@file    stacktest.c

@author  Daniel Zorychta

@brief   Program of the test appset: prints stack sizes of its threads, tests of
         __PROGRAMS_STACK_LIST__ of the appset configuration (tools/simtest.py)

        MIT License

        Copyright (C) 2026 Daniel Zorychta <daniel.zorychta@gmail.com>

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
#include <stdio.h>
#include <stdlib.h>
#include <iso646.h>
#include <unistd.h>
#include <dnx/os.h>
#include <dnx/thread.h>

/*==============================================================================
  Local macros
==============================================================================*/
#define TIMEOUT 5000

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(stacktest, STACK_SIZE_2K);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  Get stack size of the calling thread (with stack of interrupts and
 *         kernel).
 *
 * @return Stack size [B], 0 on error.
 */
//==============================================================================
static int get_stack_size(void)
{
        thread_stat_t stat;
        return (thread_stat(getpid(), thread_current(), &stat) == 0) ? stat.stack_size : 0;
}

//==============================================================================
/**
 * @brief  Thread function.
 *
 * @param  arg          stack size of thread (int *)
 *
 * @return Always 0.
 */
//==============================================================================
static int thread_func(void *arg)
{
        *(int *)arg = get_stack_size();
        return 0;
}

//==============================================================================
/**
 * @brief  Main function: main thread is created with stack STACK_SIZE_2K,
 *         other thread with STACK_SIZE_4K.
 *
 * @param  argc         argument count
 * @param  argv         arguments
 *
 * @return Exit status.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        (void)argc;
        (void)argv;

        const thread_attr_t attr = {
                .stack_size = STACK_SIZE_4K,
                .priority = PRIORITY_NORMAL,
                .detached = false,
        };

        int size = 0;
        tid_t tid = thread_create(thread_func, &attr, &size);
        if ((tid == 0) or (thread_join2(tid, NULL, TIMEOUT) != 0)) {
                puts("STACK: thread error");
                return EXIT_FAILURE;
        }

        printf("STACK: main %d thread %d\n", get_stack_size(), size);

        return EXIT_SUCCESS;
}
