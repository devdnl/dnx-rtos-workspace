/*==============================================================================
File    i2cbus.h

Author  Daniel Zorychta

Brief   Common part of programs i2cdetect, i2cget and i2cset: device of I2C
        bus (temporary device file created by driver_init() or existing device
        file), configuration of address and sub-address (register) size.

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

#pragma once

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
#include <sys/mount.h>
#include <sys/stat.h>
#include <dnx/thread.h>
#include <dnx/misc.h>

/*==============================================================================
  Exported macros
==============================================================================*/
#define I2CBUS_TMP_DIR     "/run"
#define I2CBUS_FIRST_MINOR 255 //!< temporary device: the first tried minor number (down)
#define I2CBUS_MINOR_TRIES 16

/*==============================================================================
  Exported object types
==============================================================================*/
/** I2C bus device. */
typedef struct {
        int fd;
        int bus;   //!< bus number (temporary device)
        int minor; //!< minor number (temporary device), -1: existing device file
        char path[40];
} i2cbus_t;

/*==============================================================================
  Exported inline functions
==============================================================================*/
//==============================================================================
/**
 * @brief  Parse number (decimal, 0x hexadecimal, 0 octal).
 *
 * @param  str          string
 * @param  value        result
 *
 * @return true on success.
 */
//==============================================================================
static inline bool i2cbus_number(const char *str, unsigned long *value)
{
        char *end;
        errno = 0;
        *value = strtoul(str, &end, 0);
        return (end != str) and (*end == '\0') and (errno == 0);
}

//==============================================================================
/**
 * @brief  Open bus: number of bus (temporary device file is created, root
 *         only) or path of existing device file of the bus (its address is
 *         changed by the program).
 *
 * @param  bus          bus
 * @param  arg          bus number or device path
 *
 * @return true on success, otherwise message is printed.
 */
//==============================================================================
static inline bool i2cbus_open(i2cbus_t *bus, const char *arg)
{
        memset(bus, 0, sizeof(*bus));
        bus->fd = -1;
        bus->minor = -1;

        unsigned long n;
        if (i2cbus_number(arg, &n)) {
                mkdir(I2CBUS_TMP_DIR, 0777);

                int err = 0;
                for (int i = 0; i < I2CBUS_MINOR_TRIES; i++) {
                        int minor = I2CBUS_FIRST_MINOR - i;
                        snprintf(bus->path, sizeof(bus->path), I2CBUS_TMP_DIR "/.i2c%lu-%d", n, minor);

                        if (driver_init("I2C", n, minor, bus->path, NULL) == 0) {
                                bus->bus = n;
                                bus->minor = minor;
                                break;
                        }

                        err = errno;
                        if (err != EADDRINUSE) {
                                break;
                        }
                }

                if (bus->minor < 0) {
                        fprintf(stderr, "I2C bus %lu: %s\n", n, strerror(err));
                        return false;
                }
        } else {
                strlcpy(bus->path, arg, sizeof(bus->path));
        }

        bus->fd = open(bus->path, O_RDWR);
        if (bus->fd < 0) {
                fprintf(stderr, "%s: %s\n", bus->path, strerror(errno));
                if (bus->minor >= 0) {
                        driver_release("I2C", bus->bus, bus->minor);
                        remove(bus->path);
                }
                return false;
        }

        return true;
}

//==============================================================================
/**
 * @brief  Close bus (temporary device is released).
 *
 * @param  bus          bus
 */
//==============================================================================
static inline void i2cbus_close(i2cbus_t *bus)
{
        if (bus->fd >= 0) {
                close(bus->fd);
                bus->fd = -1;
        }

        if (bus->minor >= 0) {
                driver_release("I2C", bus->bus, bus->minor);
                remove(bus->path);
                bus->minor = -1;
        }
}

//==============================================================================
/**
 * @brief  Select device.
 *
 * @param  bus          bus
 * @param  addr         7-bit address (10-bit when > 0x7F)
 * @param  reg_bytes    number of bytes of register address (0..4)
 *
 * @return true on success.
 */
//==============================================================================
static inline bool i2cbus_select(i2cbus_t *bus, u16_t addr, int reg_bytes)
{
        I2C_config_t cfg = {
                .address = addr,
                .sub_addr_mode = (I2C_sub_addr_mode_t)reg_bytes,
                .addr_10bit = addr > 0x7F,
                .mode = I2C_MODE__MASTER,
        };

        return ioctl(bus->fd, IOCTL_I2C__CONFIGURE, &cfg) == 0;
}

//==============================================================================
/**
 * @brief  Read data (from register when register size > 0).
 *
 * @param  bus          bus
 * @param  reg          register address
 * @param  buf          buffer
 * @param  len          number of bytes
 *
 * @return true on success.
 */
//==============================================================================
static inline bool i2cbus_read(i2cbus_t *bus, u32_t reg, void *buf, size_t len)
{
        if (lseek(bus->fd, reg, SEEK_SET) < 0) {
                return false;
        }
        ssize_t n = read(bus->fd, buf, len);
        if ((n >= 0) and (n != (ssize_t)len)) {
                errno = EIO; // short read: no answer of device
        }
        return n == (ssize_t)len;
}

//==============================================================================
/**
 * @brief  Write data (to register when register size > 0).
 *
 * @param  bus          bus
 * @param  reg          register address
 * @param  buf          data
 * @param  len          number of bytes
 *
 * @return true on success.
 */
//==============================================================================
static inline bool i2cbus_write(i2cbus_t *bus, u32_t reg, const void *buf, size_t len)
{
        if (lseek(bus->fd, reg, SEEK_SET) < 0) {
                return false;
        }
        ssize_t n = write(bus->fd, buf, len);
        if ((n >= 0) and (n != (ssize_t)len)) {
                errno = EIO; // short write: no answer of device
        }
        return n == (ssize_t)len;
}

/*==============================================================================
  End of file
==============================================================================*/
