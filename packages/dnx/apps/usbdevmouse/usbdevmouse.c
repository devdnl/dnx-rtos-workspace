/*==============================================================================
@file   usbdevmouse.c

@author Daniel Zorychta

@brief  USB mouse example

        MIT License

        Copyright (C) 2025 Daniel Zorychta <daniel.zorychta@gmail.com>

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
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <dnx/misc.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define DEFAULT_PATH "/dev/usbhid0"
#define STEP         10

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
PROGRAM_PARAMS(usbdevmouse, STACK_DEPTH_LOW);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  Print help.
 *
 * @param  name         program name
 */
//==============================================================================
static void print_help(const char *name)
{
        printf("Usage: %s [HID device]\n", name);
        printf("Program sends mouse reports by USB device driver (default %s).\n", DEFAULT_PATH);
        printf("Device: modprobe -i USBD 0 0 /dev/usbd -c hid0=mouse\n");
        printf("        modprobe -i USBD 0 17 %s\n", DEFAULT_PATH);
        printf("Keys (confirmed by Enter): 8 2 4 6 - movement, 7 9 - left and right button,\n");
        printf("      + - - wheel, q - exit\n");
}

//==============================================================================
/**
 * @brief  Send report.
 *
 * @param  fd           HID device
 * @param  report       report
 *
 * @return On success true is returned.
 */
//==============================================================================
static bool send(int fd, const USBD_HID_mouse_report_t *report)
{
        if (write(fd, report, sizeof(*report)) != sizeof(*report)) {
                perror("report");
                return false;
        }

        return true;
}

//==============================================================================
/**
 * @brief  Program main function.
 *
 * @param  argc         argument count
 * @param  argv         arguments
 *
 * @return Exit status.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        const char *path = (argc > 1) ? argv[1] : DEFAULT_PATH;

        if ((argc > 2) or (path[0] == '-')) {
                print_help(argv[0]);
                return EXIT_FAILURE;
        }

        int fd = open(path, O_RDWR);
        if (fd < 0) {
                perror(path);
                return EXIT_FAILURE;
        }

        int ch;

        while (((ch = getchar()) != EOF) and (ch != 'q')) {
                USBD_HID_mouse_report_t report;
                memset(&report, 0, sizeof(report));

                switch (ch) {
                case '8':
                        report.y = -STEP;
                        break;
                case '2':
                        report.y = STEP;
                        break;
                case '4':
                        report.x = -STEP;
                        break;
                case '6':
                        report.x = STEP;
                        break;
                case '7':
                        report.buttons = USBD_HID_MOUSE_BUTTON__LEFT;
                        break;
                case '9':
                        report.buttons = USBD_HID_MOUSE_BUTTON__RIGHT;
                        break;
                case '+':
                        report.wheel = 1;
                        break;
                case '-':
                        report.wheel = -1;
                        break;
                default:
                        continue;
                }

                if (send(fd, &report) and (report.buttons != 0)) {
                        /* release button */
                        report.buttons = 0;
                        send(fd, &report);
                }
        }

        close(fd);

        return EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
