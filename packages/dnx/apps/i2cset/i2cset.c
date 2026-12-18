/*==============================================================================
File    i2cset.c

Author  Daniel Zorychta

Brief   Write registers or data of I2C device.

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
#define MAX_BYTES 64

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
PROGRAM_PARAMS(i2cset, STACK_DEPTH_LOW);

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
        printf("Usage: %s [-w BYTES] BUS|DEVICE ADDRESS REGISTER VALUE...\n", name);
        printf("Write bytes VALUE... to REGISTER of I2C device.\n");
        printf("  BUS       bus number (temporary device file is created, root only)\n");
        printf("  DEVICE    device file of the bus (its address is changed)\n");
        printf("  ADDRESS   7-bit address, e.g. 0x20\n");
        printf("  -w BYTES  size of register address 0..4 (default 1, e.g. EEPROM: 2),\n");
        printf("            0: no register, REGISTER is the first byte of data\n");
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        unsigned long width = 1;
        int first = 0;

        for (int i = 1; i < argc; i++) {
                if (isstreq(argv[i], "-w") and (i + 1 < argc)) {
                        if (not i2cbus_number(argv[++i], &width) or (width > 4)) {
                                fprintf(stderr, "i2cset: invalid register size '%s'\n", argv[i]);
                                return EXIT_FAILURE;
                        }
                } else if (isstreq(argv[i], "-y")) {
                        // compatibility with Linux i2cset
                } else if (isstreq(argv[i], "-h") or isstreq(argv[i], "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else {
                        first = i;
                        break;
                }
        }

        if ((first == 0) or ((argc - first) < 4)) {
                print_help(argv[0]);
                return EXIT_FAILURE;
        }

        unsigned long addr, reg = 0;
        if (not i2cbus_number(argv[first + 1], &addr) or (addr > 0x3FF)) {
                fprintf(stderr, "i2cset: invalid address '%s'\n", argv[first + 1]);
                return EXIT_FAILURE;
        }

        int vfirst = first + 3;
        if (width == 0) {
                vfirst = first + 2; // REGISTER is the first byte
        } else if (not i2cbus_number(argv[first + 2], &reg)) {
                fprintf(stderr, "i2cset: invalid register '%s'\n", argv[first + 2]);
                return EXIT_FAILURE;
        }

        size_t len = 0;
        for (int i = vfirst; i < argc; i++) {
                unsigned long v;
                if (not i2cbus_number(argv[i], &v) or (v > 0xFF)) {
                        fprintf(stderr, "i2cset: invalid byte '%s'\n", argv[i]);
                        return EXIT_FAILURE;
                }
                if (len >= MAX_BYTES) {
                        fprintf(stderr, "i2cset: too many bytes (max %u)\n", MAX_BYTES);
                        return EXIT_FAILURE;
                }
                global->buf[len++] = v;
        }

        if (not i2cbus_open(&global->bus, argv[first])) {
                return EXIT_FAILURE;
        }

        int ret = EXIT_FAILURE;

        if (not i2cbus_select(&global->bus, addr, width)) {
                fprintf(stderr, "i2cset: configuration: %s\n", strerror(errno));

        } else if (not i2cbus_write(&global->bus, reg, global->buf, len)) {
                fprintf(stderr, "i2cset: device 0x%02lx: %s\n", addr, strerror(errno));

        } else {
                ret = EXIT_SUCCESS;
        }

        i2cbus_close(&global->bus);

        return ret;
}

/*==============================================================================
  End of file
==============================================================================*/
