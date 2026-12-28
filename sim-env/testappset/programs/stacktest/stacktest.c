/*==============================================================================
@file    stacktest.c

@author  Daniel Zorychta

@brief   Program of the test appset: prints stack sizes of its threads, tests of
         __PROGRAMS_STACK_LIST__ of the appset configuration (tools/simtest.py).
         With an argument the program overflows its stack: test of the MPU stack
         guard of the kernel (__OS_STACK_GUARD_SIZE__) on a microcontroller
         (tools/hiltest.py), the program shall be terminated (APP CRASH, STACKOVF)
         and the system shall work.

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
#include <string.h>
#include <iso646.h>
#include <unistd.h>
#include <dnx/os.h>
#include <dnx/thread.h>

/*==============================================================================
  Local macros
==============================================================================*/
#define TIMEOUT 5000

/* recursion depth, enough to overflow the stack */
#define LEVELS 10000

/* busy waiting at each level, longer than the period of system tick */
#define IRQ_WAIT_LOOPS 40000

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
 * @brief  Get stack size of the calling thread (with space for context and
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
 * @brief  Recursion with small stack frames.
 *
 * @param  level        number of levels
 *
 * @return Not important value (blocks tail call optimization).
 */
//==============================================================================
__attribute__((noinline)) static int overflow_call(int level)
{
        volatile int value = level;
        return (level > 0) ? (overflow_call(level - 1) + value) : 0;
}

//==============================================================================
/**
 * @brief  Recursion with floating point numbers (larger exception frame).
 *
 * @param  level        number of levels
 * @param  value        any value
 *
 * @return Not important value.
 */
//==============================================================================
__attribute__((noinline)) static float overflow_fpu(int level, float value)
{
        volatile float x = value * 1.5f;
        return (level > 0) ? (overflow_fpu(level - 1, x) + x) : x;
}

//==============================================================================
/**
 * @brief  Recursion with time for interrupts at each level (registers of the
 *         thread are written to its stack by interrupt).
 *
 * @param  level        number of levels
 *
 * @return Not important value.
 */
//==============================================================================
__attribute__((noinline)) static int overflow_irq(int level)
{
        volatile int value = 0;
        while (value < IRQ_WAIT_LOOPS) {
                value++;
        }

        return (level > 0) ? (overflow_irq(level - 1) + value) : 0;
}

//==============================================================================
/**
 * @brief  Write below the stack by pointer (stack pointer is correct).
 *
 * @return Not important value.
 */
//==============================================================================
__attribute__((noinline)) static int overflow_write(void)
{
        volatile char buf[4];
        volatile char *p = buf;

        for (int i = 0; i < LEVELS; i++) {
                *p-- = 0;
        }

        return buf[0];
}

//==============================================================================
/**
 * @brief  Overflow stack of the calling thread.
 *
 * @param  arg          test name (char *)
 *
 * @return 1 when the stack was not overflowed.
 */
//==============================================================================
static int overflow_thread(void *arg)
{
        const char *test = arg;

        if (strcmp(test, "call") == 0) {
                return overflow_call(LEVELS) ? 1 : 0;

        } else if (strcmp(test, "fpu") == 0) {
                return (overflow_fpu(LEVELS, 1.0f) > 0) ? 1 : 0;

        } else if (strcmp(test, "irq") == 0) {
                return overflow_irq(LEVELS) ? 1 : 0;

        } else if (strcmp(test, "write") == 0) {
                return overflow_write() ? 1 : 0;
        }

        return 1;
}

//==============================================================================
/**
 * @brief  Main function: main thread is created with stack STACK_SIZE_2K,
 *         other thread with STACK_SIZE_4K. Arguments:
 *           <call|fpu|irq|write> [thread]
 *         overflow stack of the main thread or of the other thread.
 *
 * @param  argc         argument count
 * @param  argv         arguments
 *
 * @return Exit status.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        const thread_attr_t attr = {
                .stack_size = STACK_SIZE_4K,
                .priority = PRIORITY_NORMAL,
                .detached = false,
        };

        if (argc > 1) {
                if (argc > 2) {
                        thread_join2(thread_create(overflow_thread, &attr, argv[1]), NULL, TIMEOUT);
                } else {
                        overflow_thread(argv[1]);
                }

                puts("STACK: overflow not detected");
                return EXIT_FAILURE;
        }

        int size = 0;
        tid_t tid = thread_create(thread_func, &attr, &size);
        if ((tid == 0) or (thread_join2(tid, NULL, TIMEOUT) != 0)) {
                puts("STACK: thread error");
                return EXIT_FAILURE;
        }

        printf("STACK: main %d thread %d\n", get_stack_size(), size);

        return EXIT_SUCCESS;
}
