/*==============================================================================
File    gpioget.c

Author  Daniel Zorychta

Brief   Read states of GPIO pins.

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
#include <dnx/misc.h>
#include "gpiopin.h"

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
        char name[16];
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(gpioget, STACK_DEPTH_LOW);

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
        printf("Usage: %s [-d DEVICE] [-n] PIN...\n", name);
        printf("Print states of GPIO pins.\n");
        printf("  PIN        PA5 (port A..), 1.5 or 1:5 (port index.pin), 5 (pin of DEVICE)\n");
        printf("  -d DEVICE  GPIO device file (default: /dev/gpio, /dev/GPIOA, ...)\n");
        printf("  -n         print only values (0/1), one per line\n");
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        const char *dev = NULL;
        bool values = false;
        int first = argc;

        for (int i = 1; i < argc; i++) {
                if (isstreq(argv[i], "-d") and (i + 1 < argc)) {
                        dev = argv[++i];
                } else if (isstreq(argv[i], "-n")) {
                        values = true;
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

        int fd = gpiopin_open(dev);
        if (fd < 0) {
                return EXIT_FAILURE;
        }

        int ret = EXIT_SUCCESS;

        for (int i = first; i < argc; i++) {
                const char *s = argv[i];
                gpiopin_t pin;

                if (not gpiopin_parse(&s, &pin) or (*s != '\0')) {
                        fprintf(stderr, "gpioget: invalid pin '%s'\n", argv[i]);
                        ret = EXIT_FAILURE;
                        continue;
                }

                int state = gpiopin_get(fd, &pin);
                if (state < 0) {
                        fprintf(stderr, "gpioget: %s: %s\n", argv[i], strerror(errno));
                        ret = EXIT_FAILURE;
                } else if (values) {
                        printf("%d\n", state);
                } else {
                        printf("%s=%d\n", gpiopin_name(&pin, global->name, sizeof(global->name)), state);
                }
        }

        close(fd);

        return ret;
}

/*==============================================================================
  End of file
==============================================================================*/
