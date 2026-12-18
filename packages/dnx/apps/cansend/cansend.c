/*==============================================================================
File    cansend.c

Author  Daniel Zorychta

Brief   Send CAN frame (frame format of Linux can-utils cansend).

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
#define SEND_TIMEOUT_MS 1000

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
        CAN_msg_t msg;
};

static const u8_t FD_LENGTHS[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 12, 16, 20, 24, 32, 48, 64};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(cansend, STACK_DEPTH_LOW);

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
        printf("Usage: %s [-n COUNT] [-i MS] DEVICE FRAME\n", name);
        printf("Send CAN frame (device configured by modprobe, controller in normal mode).\n");
        printf("  FRAME   ID#DATA: classic frame, e.g. 123#DEADBEEF, 1F334455#11.22.33\n");
        printf("          ID#R[LEN]: remote frame, e.g. 123#R or 123#R4\n");
        printf("          ID##FDATA: CAN FD frame, F: flags (1: bit rate switch), e.g. 123##1112233\n");
        printf("          ID: 3 hex digits standard, 8 hex digits extended identifier\n");
        printf("  -n COUNT  send frame COUNT times (default 1)\n");
        printf("  -i MS     interval between frames\n");
}

//==============================================================================
/**
 * @brief  Parse frame.
 *
 * @param  str          frame string
 * @param  msg          result
 *
 * @return true on success.
 */
//==============================================================================
static bool parse_frame(const char *str, CAN_msg_t *msg)
{
        memset(msg, 0, sizeof(*msg));

        const char *hash = strchr(str, '#');
        if (not hash) {
                return false;
        }

        size_t idlen = hash - str;
        if ((idlen != 3) and (idlen != 8)) {
                return false;
        }

        for (size_t i = 0; i < idlen; i++) {
                if (not isxdigit((unsigned char)str[i])) {
                        return false;
                }
        }

        msg->ID = strtoul(str, NULL, 16);
        msg->extended_ID = (idlen == 8);
        if ((msg->extended_ID and (msg->ID > 0x1FFFFFFF)) or (not msg->extended_ID and (msg->ID > 0x7FF))) {
                return false;
        }

        const char *d = hash + 1;
        size_t max = 8;
        msg->frame_mode = CAN_FRAME_MODE__CLASSIC;

        if (*d == 'R') {
                msg->remote_transmission = true;
                d++;
                msg->data_length = 0;
                if (*d) {
                        if (not isdigit((unsigned char)*d) or d[1] or (*d > '8')) {
                                return false;
                        }
                        msg->data_length = *d - '0';
                }
                return true;
        }

        if (*d == '#') {
                d++;
                if (not isxdigit((unsigned char)*d)) {
                        return false;
                }
                int flags = isdigit((unsigned char)*d) ? (*d - '0') : (toupper((unsigned char)*d) - 'A' + 10);
                msg->frame_mode = (flags & 1) ? CAN_FRAME_MODE__FD_WITH_BIT_RATE_SWITCH
                                              : CAN_FRAME_MODE__FD_WITHOUT_BIT_RATE_SWITCH;
                d++;
                max = 64;
        }

        size_t n = 0;
        while (*d) {
                if (*d == '.') {
                        d++;
                        continue;
                }
                if (not isxdigit((unsigned char)d[0]) or not isxdigit((unsigned char)d[1]) or (n >= max)) {
                        return false;
                }
                char hex[3] = {d[0], d[1], '\0'};
                msg->data[n++] = strtoul(hex, NULL, 16);
                d += 2;
        }

        /* CAN FD: length rounded up to valid DLC length (padding 0) */
        if (max == 64) {
                for (size_t i = 0; i < ARRAY_SIZE(FD_LENGTHS); i++) {
                        if (FD_LENGTHS[i] >= n) {
                                n = FD_LENGTHS[i];
                                break;
                        }
                }
        }

        msg->data_length = n;

        return true;
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        unsigned long count = 1;
        unsigned long interval = 0;
        const char *arg[2] = {NULL};
        int nargs = 0;

        for (int i = 1; i < argc; i++) {
                if (isstreq(argv[i], "-n") and (i + 1 < argc)) {
                        count = strtoul(argv[++i], NULL, 0);
                } else if (isstreq(argv[i], "-i") and (i + 1 < argc)) {
                        interval = strtoul(argv[++i], NULL, 0);
                } else if (isstreq(argv[i], "-h") or isstreq(argv[i], "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else if (nargs < 2) {
                        arg[nargs++] = argv[i];
                } else {
                        fprintf(stderr, "cansend: too many arguments\n");
                        return EXIT_FAILURE;
                }
        }

        if (nargs != 2) {
                print_help(argv[0]);
                return EXIT_FAILURE;
        }

        if (not parse_frame(arg[1], &global->msg)) {
                fprintf(stderr, "cansend: invalid frame '%s' (-h: help)\n", arg[1]);
                return EXIT_FAILURE;
        }

        int fd = open(arg[0], O_RDWR);
        if (fd < 0) {
                fprintf(stderr, "cansend: %s: %s\n", arg[0], strerror(errno));
                return EXIT_FAILURE;
        }

        static const u32_t timeout = SEND_TIMEOUT_MS;
        ioctl(fd, IOCTL_CAN__SET_SEND_TIMEOUT, &timeout);

        int ret = EXIT_SUCCESS;

        for (unsigned long n = 0; n < count; n++) {
                if (ioctl(fd, IOCTL_CAN__SEND_MSG, &global->msg) != 0) {
                        fprintf(stderr, "cansend: %s: %s\n", arg[0], strerror(errno));
                        ret = EXIT_FAILURE;
                        break;
                }

                if (interval and (n + 1 < count)) {
                        msleep(interval);
                }
        }

        close(fd);

        return ret;
}

/*==============================================================================
  End of file
==============================================================================*/
