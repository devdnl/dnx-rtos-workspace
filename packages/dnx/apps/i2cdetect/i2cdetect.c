/*==============================================================================
File    i2cdetect.c

Author  Daniel Zorychta

Brief   Detect devices on I2C bus (read of one byte from each address).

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
#include "i2cbus.h"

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
        i2cbus_t bus;
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(i2cdetect, STACK_DEPTH_LOW);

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
        printf("Usage: %s [-a] [-l] BUS|DEVICE\n", name);
        printf("Detect devices on I2C bus: one byte is read from each address.\n");
        printf("  BUS     bus number (temporary device file is created, root only)\n");
        printf("  DEVICE  device file of the bus (its address is changed)\n");
        printf("  -a      all addresses 0x00-0x7F (default 0x03-0x77)\n");
        printf("  -l      list of found addresses (one per line)\n");
        printf("Some devices can change state when they are read (e.g. FIFO, interrupt flags).\n");
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        bool all = false;
        bool list = false;
        const char *bus = NULL;

        for (int i = 1; i < argc; i++) {
                if (isstreq(argv[i], "-a")) {
                        all = true;
                } else if (isstreq(argv[i], "-l")) {
                        list = true;
                } else if (isstreq(argv[i], "-y")) {
                        // compatibility with Linux i2cdetect: no question
                } else if (isstreq(argv[i], "-h") or isstreq(argv[i], "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else if ((argv[i][0] != '-') and not bus) {
                        bus = argv[i];
                } else {
                        fprintf(stderr, "i2cdetect: invalid option '%s' (-h: help)\n", argv[i]);
                        return EXIT_FAILURE;
                }
        }

        if (not bus) {
                print_help(argv[0]);
                return EXIT_FAILURE;
        }

        if (not i2cbus_open(&global->bus, bus)) {
                return EXIT_FAILURE;
        }

        int first = all ? 0x00 : 0x03;
        int last = all ? 0x7F : 0x77;

        if (not list) {
                printf("     0  1  2  3  4  5  6  7  8  9  a  b  c  d  e  f\n");
        }

        for (int row = 0; row < 0x80; row += 16) {
                if (not list) {
                        printf("%02x:", row);
                }

                for (int col = 0; col < 16; col++) {
                        int addr = row + col;

                        if ((addr < first) or (addr > last)) {
                                if (not list) {
                                        printf("   ");
                                }
                                continue;
                        }

                        u8_t byte;
                        bool ack = i2cbus_select(&global->bus, addr, 0) and
                                i2cbus_read(&global->bus, 0, &byte, 1);

                        if (list) {
                                if (ack) {
                                        printf("0x%02x\n", addr);
                                }
                        } else {
                                printf(ack ? " %02x" : " --", addr);
                        }

                        if (process_is_terminate_requested()) {
                                break;
                        }
                }

                if (not list) {
                        printf("\n");
                }
        }

        i2cbus_close(&global->bus);

        return EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
