/*==============================================================================
@file    irqtest.c

@author

@brief   ioctl requests of IRQ driver in simulator. Program is started by
         sim-env/tests/irq.lua, which sets the counter of the line in the board
         model and checks the counter read by the program ("COUNT <n>"); with
         mode "catch" or "timeout" it checks IOCTL_IRQ__CATCH against a line
         counting in the board (success) or an idle line (ETIME), with
         mode "trigger" IOCTL_IRQ__TRIGGER.

        MIT License

        Permission is hereby granted, free of charge, to any person obtaining a
        copy of this software and associated documentation files (the
        "Software"), to deal in the Software without restriction, including
        without limitation the rights to use, copy, modify, merge, publish,
        distribute, sublicense, and/or sell copies of the Software, and to
        permit persons to whom the Software is furnished to do so, subject to
        the following conditions:

        The above copyright notice and this permission notice shall be included
        in all copies or substantial portions of the Software.

        THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
        OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
        MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
        IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
        CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
        TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
        SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

==============================================================================*/
/*==============================================================================
  Include files
==============================================================================*/
#include <errno.h>
#include <iso646.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        unsigned failed;
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(irqtest, STACK_SIZE_1K);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  Count and print failed check.
 *
 * @param  ok           check result
 * @param  name         check name
 */
//==============================================================================
static void check(bool ok, const char *name)
{
        if (not ok) {
                global->failed++;
                printf("FAILED: %s\n", name);
        }
}

//==============================================================================
/**
 * @brief  Program main function.
 *
 * @param  argc         argument count
 * @param  argv         argument values (device file of IRQ line, mode, timeout)
 *
 * @return EXIT_SUCCESS when all checks passed.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        if ((argc != 2) and (argc != 4)) {
                printf("Usage: %s <device> [catch|timeout|trigger <timeout_ms>]\n", argv[0]);
                return EXIT_FAILURE;
        }

        FILE *f = fopen(argv[1], "r+");
        if (not f) {
                perror(argv[1]);
                return EXIT_FAILURE;
        }

        int fd = fileno(f);

        uint32_t count = 0;
        check(ioctl(fd, IOCTL_IRQ__GET_COUNTER, &count) == 0, "get counter");
        printf("COUNT %u\n", count);

        IRQ_config_t cfg = IRQ_CONFIG__TRIGGER_ON_FALLING_EDGE;
        check(ioctl(fd, IOCTL_IRQ__CONFIGURE, &cfg) == 0, "configure falling edge");

        IRQ_config_t bad = (IRQ_config_t)99;
        errno = 0;
        check((ioctl(fd, IOCTL_IRQ__CONFIGURE, &bad) == -1) and (errno == EINVAL), "invalid trigger refused");

        cfg = IRQ_CONFIG__TRIGGER_ON_LOW_LEVEL;
        errno = 0;
        check((ioctl(fd, IOCTL_IRQ__CONFIGURE, &cfg) == -1) and (errno == ENOTSUP),
                "level trigger not supported");

        errno = 0;
        check((ioctl(fd, IOCTL_IRQ__GET_COUNTER, NULL) == -1) and (errno == EINVAL),
                "get counter without argument refused");

        if (argc == 4) {
                uint32_t timeout = strtoul(argv[3], NULL, 10);
                puts("WAIT");

                if (strcmp(argv[2], "catch") == 0) {
                        check(ioctl(fd, IOCTL_IRQ__CATCH, &timeout) == 0, "catch");
                } else if (strcmp(argv[2], "timeout") == 0) {
                        errno = 0;
                        check((ioctl(fd, IOCTL_IRQ__CATCH, &timeout) == -1) and (errno == ETIME),
                                "catch timeout");
                } else if (strcmp(argv[2], "trigger") == 0) {
                        /* request without argument */
                        check(ioctl(fd, IOCTL_IRQ__TRIGGER) == 0, "software trigger");
                        check(ioctl(fd, IOCTL_IRQ__CATCH, &timeout) == 0, "catch of software trigger");

                        uint32_t now = 0;
                        check(ioctl(fd, IOCTL_IRQ__GET_COUNTER, &now) == 0, "get counter after trigger");
                        check(now == count + 1, "counter increased by software trigger");
                } else {
                        printf("Usage: %s <device> [catch|timeout|trigger <timeout_ms>]\n", argv[0]);
                        global->failed++;
                }
        }

        fclose(f);

        return global->failed ? EXIT_FAILURE : EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
