/*==============================================================================
File    usbhtest.c

Author  Daniel Zorychta

Brief   Devices connected to the USB host (USBH driver, also by hubs):
        IOCTL_USBH__GET_DEVICE_STATUS, IOCTL_USBH__GET_STATUS and
        IOCTL_USBH__GET_DISK_CONFIG. Used by tools/simtest.py.

        usbhtest <file>: all devices, usbhtest -s <file>: device of the file.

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
#include <string.h>
#include <stdbool.h>
#include <iso646.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <dnx/os.h>

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        USBH_device_status_t dev;
        USBH_disk_config_t cfg;
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(usbhtest, STACK_SIZE_1K);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  Print state of device.
 *
 * @param  name         name of line
 * @param  st           state
 */
//==============================================================================
static void show(const char *name, const USBH_status_t *st)
{
        if (st->connected) {
                printf("%s: %04X:%04X %s port %d disks %04X serial %04X%s%s pads %d\n", name, st->vid, st->pid,
                        st->serial[0] ? st->serial : "-", st->hub_port, st->disk_numbers, st->serial_numbers,
                        st->keyboard ? " keyboard" : "", st->mouse ? " mouse" : "", st->gamepads);
        } else {
                printf("%s: not connected\n", name);
        }
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        const bool single = (argc == 3) and (strcmp(argv[1], "-s") == 0);

        int fd = (argc >= 2) ? open(argv[argc - 1], O_RDONLY) : -1;
        if (fd < 0) {
                puts("usbhtest: file not opened");
                return 1;
        }

        if (single) {
                if (ioctl(fd, IOCTL_USBH__GET_STATUS, &global->dev.status) == 0) {
                        show("status", &global->dev.status);
                }

                if (ioctl(fd, IOCTL_USBH__GET_DISK_CONFIG, &global->cfg) == 0) {
                        if (global->cfg.id_used) {
                                printf("id: %04X:%04X:%s\n", global->cfg.vid, global->cfg.pid, global->cfg.serial);
                        } else {
                                puts("id: any");
                        }
                }
        } else {
                for (global->dev.device = 0; ioctl(fd, IOCTL_USBH__GET_DEVICE_STATUS, &global->dev) == 0;
                        global->dev.device++) {
                        if (global->dev.status.connected) {
                                show("device", &global->dev.status);
                        }
                }

                printf("limit: %d%s\n", global->dev.device, (errno == EINVAL) ? "" : " (incorrect error)");
        }

        close(fd);

        return 0;
}

/*==============================================================================
  End of file
==============================================================================*/
