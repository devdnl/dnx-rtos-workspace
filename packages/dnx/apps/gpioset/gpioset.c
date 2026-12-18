/*==============================================================================
File    gpioset.c

Author  Daniel Zorychta

Brief   Set states of GPIO output pins.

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
#include <stdbool.h>
#include <string.h>
#include <unistd.h>
#include <dnx/misc.h>
#include "gpiopin.h" // packages/dnx/apps/gpioget

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/

/*==============================================================================
  Local types, enums definitions
==============================================================================*/

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(gpioset, STACK_DEPTH_LOW);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  Print help message.
 *
 * @param  name         program name
 */
//==============================================================================
static void print_help(const char *name)
{
        printf("Usage: %s [-d DEVICE] [-p MS] PIN=VALUE...\n", name);
        printf("Set states of GPIO output pins (pins are not configured as outputs).\n");
        printf("  PIN        PA5 (port A..), 1.5 or 1:5 (port index.pin), 5 (pin of DEVICE)\n");
        printf("  VALUE      0, 1 or t (toggle)\n");
        printf("  -d DEVICE  GPIO device file (default: /dev/gpio, /dev/GPIOA, ...)\n");
        printf("  -p MS      pulse: states are set, then restored after MS milliseconds\n");
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        const char *dev = NULL;
        long pulse = -1;
        int first = argc;

        for (int i = 1; i < argc; i++) {
                if (isstreq(argv[i], "-d") and (i + 1 < argc)) {
                        dev = argv[++i];
                } else if (isstreq(argv[i], "-p") and (i + 1 < argc)) {
                        pulse = atol(argv[++i]);
                } else if (isstreq(argv[i], "-h") or isstreq(argv[i], "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else {
                        first = i;
                        break;
                }
        }

        if (first >= argc) {
                print_help(argv[0]);
                return EXIT_FAILURE;
        }

        /* all arguments are checked before any change */
        for (int i = first; i < argc; i++) {
                const char *s = argv[i];
                gpiopin_t pin;
                if (not gpiopin_parse(&s, &pin) or (s[0] != '=') or
                        not((isstreq(s + 1, "0") or isstreq(s + 1, "1") or isstreq(s + 1, "t")))) {
                        fprintf(stderr, "gpioset: invalid argument '%s' (PIN=0|1|t)\n", argv[i]);
                        return EXIT_FAILURE;
                }
        }

        int fd = gpiopin_open(dev);
        if (fd < 0) {
                return EXIT_FAILURE;
        }

        int ret = EXIT_SUCCESS;

        for (int pass = 0; pass < ((pulse >= 0) ? 2 : 1); pass++) {
                if (pass == 1) {
                        msleep(pulse);
                }

                for (int i = first; i < argc; i++) {
                        const char *s = argv[i];
                        gpiopin_t pin;
                        gpiopin_parse(&s, &pin);

                        int state = (s[1] == 't') ? 2 : (s[1] - '0');
                        if (pass == 1) {
                                state = (state == 2) ? 2 : not state;
                        }

                        if (not gpiopin_set(fd, &pin, state)) {
                                fprintf(stderr, "gpioset: %s: %s\n", argv[i], strerror(errno));
                                ret = EXIT_FAILURE;
                        }
                }
        }

        close(fd);

        return ret;
}

/*==============================================================================
  End of file
==============================================================================*/
