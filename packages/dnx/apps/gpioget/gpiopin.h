/*==============================================================================
File    gpiopin.h

Author  Daniel Zorychta

Brief   Common part of programs gpioget and gpioset: pin names and device of
        GPIO driver.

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
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <dnx/misc.h>

/*==============================================================================
  Exported macros
==============================================================================*/
/** Device files tried when option -d is not given. */
#define GPIOPIN_DEVICES                                                             \
        {                                                                           \
                "/dev/gpio", "/dev/GPIOA", "/dev/gpioa", "/dev/GPIO0", "/dev/gpio0" \
        }

/*==============================================================================
  Exported object types
==============================================================================*/
/** Pin. */
typedef struct {
        int port; //!< port index, -1: port of opened device
        int pin;  //!< pin index
} gpiopin_t;

/*==============================================================================
  Exported inline functions
==============================================================================*/
//==============================================================================
/**
 * @brief  Parse pin: "PA5" (port A = 0), "1.5" or "1:5" (port.pin), "5" (pin
 *         of port of opened device).
 *
 * @param  str          string (moved after the pin)
 * @param  pin          result
 *
 * @return true on success.
 */
//==============================================================================
static inline bool gpiopin_parse(const char **str, gpiopin_t *pin)
{
        const char *s = *str;
        char *end;

        pin->port = -1;

        if (((s[0] == 'P') or (s[0] == 'p')) and isalpha((unsigned char)s[1])) {
                pin->port = toupper((unsigned char)s[1]) - 'A';
                s += 2;
        }

        if (not isdigit((unsigned char)*s)) {
                return false;
        }

        unsigned long n = strtoul(s, &end, 10);
        if (((*end == '.') or (*end == ':')) and (pin->port < 0)) {
                pin->port = n;
                s = end + 1;
                if (not isdigit((unsigned char)*s)) {
                        return false;
                }
                n = strtoul(s, &end, 10);
        }

        if (n > 255) {
                return false;
        }

        pin->pin = n;
        *str = end;

        return true;
}

//==============================================================================
/**
 * @brief  Print pin name.
 *
 * @param  pin          pin
 * @param  buf          buffer
 * @param  len          buffer size
 *
 * @return Buffer.
 */
//==============================================================================
static inline const char *gpiopin_name(const gpiopin_t *pin, char *buf, size_t len)
{
        if (pin->port < 0) {
                snprintf(buf, len, "%d", pin->pin);
        } else if (pin->port < 26) {
                snprintf(buf, len, "P%c%d", 'A' + pin->port, pin->pin);
        } else {
                snprintf(buf, len, "%d.%d", pin->port, pin->pin);
        }
        return buf;
}

//==============================================================================
/**
 * @brief  Open device of GPIO driver.
 *
 * @param  dev          device path (NULL: default devices)
 *
 * @return Descriptor or -1 (message printed).
 */
//==============================================================================
static inline int gpiopin_open(const char *dev)
{
        if (dev) {
                int fd = open(dev, O_RDWR);
                if (fd < 0) {
                        fprintf(stderr, "%s: %s\n", dev, strerror(errno));
                }
                return fd;
        }

        static const char *const DEV[] = GPIOPIN_DEVICES;
        for (size_t i = 0; i < ARRAY_SIZE(DEV); i++) {
                int fd = open(DEV[i], O_RDWR);
                if (fd >= 0) {
                        return fd;
                }
        }

        fprintf(stderr, "GPIO device not found (option -d)\n");
        return -1;
}

//==============================================================================
/**
 * @brief  Read pin state.
 *
 * @param  fd           device
 * @param  pin          pin
 *
 * @return State (0, 1) or -1.
 */
//==============================================================================
static inline int gpiopin_get(int fd, const gpiopin_t *pin)
{
        if (pin->port < 0) {
                GPIO_pin_state_t st = {.pin_idx = pin->pin};
                return (ioctl(fd, IOCTL_GPIO__GET_PIN_STATE, &st) == 0) ? (st.state != 0) : -1;
        }

        GPIO_pin_in_port_state_t st = {.pin = {.port_idx = pin->port, .pin_idx = pin->pin}};
        return (ioctl(fd, IOCTL_GPIO__GET_PIN_IN_PORT_STATE, &st) == 0) ? (st.state != 0) : -1;
}

//==============================================================================
/**
 * @brief  Set pin state.
 *
 * @param  fd           device
 * @param  pin          pin
 * @param  state        0, 1 or 2 (toggle)
 *
 * @return true on success.
 */
//==============================================================================
static inline bool gpiopin_set(int fd, const gpiopin_t *pin, int state)
{
        if (pin->port < 0) {
                if (state == 2) {
                        u8_t idx = pin->pin;
                        return ioctl(fd, IOCTL_GPIO__TOGGLE_PIN, &idx) == 0;
                }
                GPIO_pin_state_t st = {.pin_idx = pin->pin, .state = state};
                return ioctl(fd, IOCTL_GPIO__SET_PIN_STATE, &st) == 0;
        }

        GPIO_pin_in_port_t p = {.port_idx = pin->port, .pin_idx = pin->pin};
        if (state == 2) {
                return ioctl(fd, IOCTL_GPIO__TOGGLE_PIN_IN_PORT, &p) == 0;
        }

        GPIO_pin_in_port_state_t st = {.pin = p, .state = state};
        return ioctl(fd, IOCTL_GPIO__SET_PIN_IN_PORT_STATE, &st) == 0;
}

/*==============================================================================
  End of file
==============================================================================*/
