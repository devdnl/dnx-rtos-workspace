/*==============================================================================
File    candump.c

Author  Daniel Zorychta

Brief   Print received CAN frames (format of Linux can-utils candump).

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
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <dnx/misc.h>
#include <dnx/os.h>
#include <dnx/thread.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define RECV_TIMEOUT_MS 200
#define ETX             0x03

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

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(candump, STACK_DEPTH_LOW);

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
        printf("Usage: %s [-n COUNT] [-t] [-f ID:MASK] DEVICE\n", name);
        printf("Print received CAN frames until CTRL+C (device configured by modprobe).\n");
        printf("  -n COUNT    finish after COUNT frames\n");
        printf("  -t          time stamp (uptime in seconds)\n");
        printf("  -f ID:MASK  print only frames with (frame ID & MASK) == (ID & MASK), hex\n");
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        const char *dev = NULL;
        unsigned long count = 0;
        bool stamp = false;
        u32_t fid = 0, fmask = 0;

        for (int i = 1; i < argc; i++) {
                if (isstreq(argv[i], "-n") and (i + 1 < argc)) {
                        count = strtoul(argv[++i], NULL, 0);
                } else if (isstreq(argv[i], "-t")) {
                        stamp = true;
                } else if (isstreq(argv[i], "-f") and (i + 1 < argc)) {
                        char *end;
                        fid = strtoul(argv[++i], &end, 16);
                        if (*end != ':') {
                                fprintf(stderr, "candump: invalid filter '%s' (ID:MASK)\n", argv[i]);
                                return EXIT_FAILURE;
                        }
                        fmask = strtoul(end + 1, NULL, 16);
                } else if (isstreq(argv[i], "-h") or isstreq(argv[i], "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else if ((argv[i][0] != '-') and not dev) {
                        dev = argv[i];
                } else {
                        fprintf(stderr, "candump: invalid option '%s' (-h: help)\n", argv[i]);
                        return EXIT_FAILURE;
                }
        }

        if (not dev) {
                print_help(argv[0]);
                return EXIT_FAILURE;
        }

        int fd = open(dev, O_RDWR);
        if (fd < 0) {
                fprintf(stderr, "candump: %s: %s\n", dev, strerror(errno));
                return EXIT_FAILURE;
        }

        static const u32_t timeout = RECV_TIMEOUT_MS;
        ioctl(fd, IOCTL_CAN__SET_RECV_TIMEOUT, &timeout);

        const char *name = strrchr(dev, '/');
        name = name ? name + 1 : dev;

        ioctl(fileno(stdin), IOCTL_VFS__NON_BLOCKING_RD_MODE);

        unsigned long received = 0;
        int ret = EXIT_SUCCESS;

        while (not process_is_terminate_requested()) {
                clearerr(stdin);
                if (getchar() == ETX) {
                        break;
                }

                if (ioctl(fd, IOCTL_CAN__RECV_MSG, &global->msg) != 0) {
                        if ((errno == ETIME) or (errno == EAGAIN)) {
                                continue;
                        }
                        fprintf(stderr, "candump: %s: %s\n", dev, strerror(errno));
                        ret = EXIT_FAILURE;
                        break;
                }

                const CAN_msg_t *m = &global->msg;
                if ((m->ID & fmask) != (fid & fmask)) {
                        continue;
                }

                if (stamp) {
                        u32_t t = get_uptime_ms();
                        printf("(%lu.%03lu) ", (unsigned long)(t / 1000), (unsigned long)(t % 1000));
                }

                printf("%s  %*lX  ", name, m->extended_ID ? 8 : 3, (unsigned long)m->ID);

                if (m->frame_mode == CAN_FRAME_MODE__CLASSIC) {
                        printf("[%lu] ", (unsigned long)m->data_length);
                } else {
                        printf("[%02lu]%s ", (unsigned long)m->data_length,
                                (m->frame_mode == CAN_FRAME_MODE__FD_WITH_BIT_RATE_SWITCH) ? " B" : "");
                }

                if (m->remote_transmission) {
                        printf(" remote request");
                } else {
                        for (u32_t i = 0; (i < m->data_length) and (i < sizeof(m->data)); i++) {
                                printf(" %02X", m->data[i]);
                        }
                }

                printf("\n");

                if (count and (++received >= count)) {
                        break;
                }
        }

        ioctl(fileno(stdin), IOCTL_VFS__DEFAULT_RD_MODE);

        close(fd);

        return ret;
}

/*==============================================================================
  End of file
==============================================================================*/
