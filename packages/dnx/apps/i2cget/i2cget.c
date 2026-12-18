/*==============================================================================
File    i2cget.c

Author  Daniel Zorychta

Brief   Read registers or data of I2C device.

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
#include <errno.h>
#include <dnx/misc.h>
#include "i2cbus.h" // packages/dnx/apps/i2cdetect

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define MAX_BYTES 256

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
        i2cbus_t bus;
        u8_t buf[MAX_BYTES];
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(i2cget, STACK_DEPTH_LOW);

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
        printf("Usage: %s [-w BYTES] BUS|DEVICE ADDRESS [REGISTER [COUNT]]\n", name);
        printf("Read COUNT bytes (default 1) from REGISTER of I2C device (no REGISTER: plain read).\n");
        printf("  BUS       bus number (temporary device file is created, root only)\n");
        printf("  DEVICE    device file of the bus (its address is changed)\n");
        printf("  ADDRESS   7-bit address, e.g. 0x50\n");
        printf("  -w BYTES  size of register address 1..4 (default 1, e.g. EEPROM: 2)\n");
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        unsigned long width = 1;
        const char *arg[4] = {NULL};
        int nargs = 0;

        for (int i = 1; i < argc; i++) {
                if (isstreq(argv[i], "-w") and (i + 1 < argc)) {
                        if (not i2cbus_number(argv[++i], &width) or (width < 1) or (width > 4)) {
                                fprintf(stderr, "i2cget: invalid register size '%s'\n", argv[i]);
                                return EXIT_FAILURE;
                        }
                } else if (isstreq(argv[i], "-y")) {
                        // compatibility with Linux i2cget
                } else if (isstreq(argv[i], "-h") or isstreq(argv[i], "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else if (nargs < 4) {
                        arg[nargs++] = argv[i];
                } else {
                        fprintf(stderr, "i2cget: too many arguments\n");
                        return EXIT_FAILURE;
                }
        }

        unsigned long addr, reg = 0, count = 1;
        if ((nargs < 2) or not i2cbus_number(arg[1], &addr) or (addr > 0x3FF)) {
                print_help(argv[0]);
                return EXIT_FAILURE;
        }

        if ((nargs >= 3) and not i2cbus_number(arg[2], &reg)) {
                fprintf(stderr, "i2cget: invalid register '%s'\n", arg[2]);
                return EXIT_FAILURE;
        }

        if ((nargs >= 4) and (not i2cbus_number(arg[3], &count) or (count < 1) or (count > MAX_BYTES))) {
                fprintf(stderr, "i2cget: invalid count '%s' (1..%u)\n", arg[3], MAX_BYTES);
                return EXIT_FAILURE;
        }

        if (not i2cbus_open(&global->bus, arg[0])) {
                return EXIT_FAILURE;
        }

        int ret = EXIT_FAILURE;

        if (not i2cbus_select(&global->bus, addr, (nargs >= 3) ? width : 0)) {
                fprintf(stderr, "i2cget: configuration: %s\n", strerror(errno));

        } else if (not i2cbus_read(&global->bus, reg, global->buf, count)) {
                fprintf(stderr, "i2cget: device 0x%02lx: %s\n", addr, strerror(errno));

        } else {
                for (unsigned long i = 0; i < count; i++) {
                        printf("0x%02x%c", global->buf[i],
                                ((i + 1 == count) or ((i + 1) % 16 == 0)) ? '\n' : ' ');
                }
                ret = EXIT_SUCCESS;
        }

        i2cbus_close(&global->bus);

        return ret;
}

/*==============================================================================
  End of file
==============================================================================*/
