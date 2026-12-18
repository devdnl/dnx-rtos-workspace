/*==============================================================================
File    spitool.c

Author  Daniel Zorychta

Brief   Full duplex transfer of SPI device (one chip select activation).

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
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <dnx/misc.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define MAX_BYTES 512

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
        u8_t tx[MAX_BYTES];
        u8_t rx[MAX_BYTES];
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(spitool, STACK_DEPTH_LOW);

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
        printf("Usage: %s [-r N] [-f BYTE] [-q] DEVICE [BYTE|HEXSTRING]...\n", name);
        printf("Send bytes to SPI device and print received bytes (full duplex, one CS activation).\n");
        printf("  DEVICE     SPI device file (configured by modprobe: CS pin, mode, clock)\n");
        printf("  BYTE       byte (0x9F, 159) or hex string with prefix x (x9f000000)\n");
        printf("  -r N       read: N bytes of FILL sent after data\n");
        printf("  -f BYTE    fill byte of read (default 0xFF)\n");
        printf("  -q         print only bytes received during read (-r)\n");
        printf("Example (JEDEC ID of flash): spitool /dev/spi-flash 0x9F -r 3 -q\n");
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        const char *dev = NULL;
        size_t len = 0;
        unsigned long rd = 0;
        unsigned long fill = 0xFF;
        bool quiet = false;

        for (int i = 1; i < argc; i++) {
                const char *a = argv[i];
                char *end;

                if (isstreq(a, "-r") and (i + 1 < argc)) {
                        rd = strtoul(argv[++i], &end, 0);
                        if (*end != '\0') {
                                fprintf(stderr, "spitool: invalid number '%s'\n", argv[i]);
                                return EXIT_FAILURE;
                        }
                } else if (isstreq(a, "-f") and (i + 1 < argc)) {
                        fill = strtoul(argv[++i], &end, 0);
                        if ((*end != '\0') or (fill > 0xFF)) {
                                fprintf(stderr, "spitool: invalid byte '%s'\n", argv[i]);
                                return EXIT_FAILURE;
                        }
                } else if (isstreq(a, "-q")) {
                        quiet = true;
                } else if (isstreq(a, "-h") or isstreq(a, "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else if (not dev) {
                        dev = a;
                } else if ((a[0] == 'x') or (a[0] == 'X')) {
                        size_t n = strlen(a + 1);
                        if ((n == 0) or (n % 2)) {
                                fprintf(stderr, "spitool: invalid hex string '%s'\n", a);
                                return EXIT_FAILURE;
                        }
                        for (size_t k = 0; k < n; k += 2) {
                                char hex[3] = {a[1 + k], a[2 + k], '\0'};
                                if (not isxdigit((unsigned char)hex[0]) or
                                        not isxdigit((unsigned char)hex[1]) or (len >= MAX_BYTES)) {
                                        fprintf(stderr, "spitool: invalid hex string '%s'\n", a);
                                        return EXIT_FAILURE;
                                }
                                global->tx[len++] = strtoul(hex, NULL, 16);
                        }
                } else {
                        unsigned long v = strtoul(a, &end, 0);
                        if ((*end != '\0') or (v > 0xFF) or (len >= MAX_BYTES)) {
                                fprintf(stderr, "spitool: invalid byte '%s'\n", a);
                                return EXIT_FAILURE;
                        }
                        global->tx[len++] = v;
                }
        }

        if (not dev or ((len + rd) == 0)) {
                print_help(argv[0]);
                return EXIT_FAILURE;
        }

        if ((len + rd) > MAX_BYTES) {
                fprintf(stderr, "spitool: too many bytes (max %u)\n", MAX_BYTES);
                return EXIT_FAILURE;
        }

        memset(&global->tx[len], fill, rd);

        int fd = open(dev, O_RDWR);
        if (fd < 0) {
                fprintf(stderr, "spitool: %s: %s\n", dev, strerror(errno));
                return EXIT_FAILURE;
        }

        SPI_transceive_t tr = {
                .tx_buffer = global->tx,
                .rx_buffer = global->rx,
                .count = len + rd,
                .separated = false,
                .next = NULL,
        };

        int ret = EXIT_SUCCESS;

        if (ioctl(fd, IOCTL_SPI__TRANSCEIVE, &tr) != 0) {
                fprintf(stderr, "spitool: %s: %s\n", dev, strerror(errno));
                ret = EXIT_FAILURE;
        } else {
                size_t from = quiet ? len : 0;
                size_t total = len + rd;
                for (size_t i = from; i < total; i++) {
                        printf("%02x%c", global->rx[i],
                                ((i + 1 == total) or ((i + 1 - from) % 16 == 0)) ? '\n' : ' ');
                }
        }

        close(fd);

        return ret;
}

/*==============================================================================
  End of file
==============================================================================*/
