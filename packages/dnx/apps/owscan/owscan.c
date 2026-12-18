/*==============================================================================
File    owscan.c

Author  Daniel Zorychta

Brief   List devices of 1-Wire bus (SEARCH ROM) and read temperature sensors.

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
#include <crc.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define MAX_DEVICES     32
#define CONVERT_T       0x44
#define READ_SCRATCHPAD 0xBE
#define CONVERSION_MS   750

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
typedef struct {
        u8_t code;
        const char *name;
        bool thermometer;
} family_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        u8_t rom[MAX_DEVICES][8];
        int count;
        int fd;
};

static const family_t FAMILY[] = {
        {0x01, "DS2401 (serial number)", false},
        {0x10, "DS18S20 (thermometer)", true},
        {0x12, "DS2406 (switch)", false},
        {0x1D, "DS2423 (counter)", false},
        {0x20, "DS2450 (ADC)", false},
        {0x22, "DS1822 (thermometer)", true},
        {0x23, "DS2433 (EEPROM 4 kbit)", false},
        {0x26, "DS2438 (battery monitor)", false},
        {0x28, "DS18B20 (thermometer)", true},
        {0x29, "DS2408 (8 channel switch)", false},
        {0x2D, "DS2431 (EEPROM 1 kbit)", false},
        {0x3A, "DS2413 (2 channel switch)", false},
        {0x3B, "MAX31850 (thermocouple)", true},
        {0x42, "DS28EA00 (thermometer)", true},
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(owscan, STACK_DEPTH_LOW);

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
        printf("Usage: %s [-a] [-t] [-s MS] DEVICE\n", name);
        printf("List devices of 1-Wire bus (ONEWIRE driver).\n");
        printf("  -a     alarm search: only devices with active alarm\n");
        printf("  -t     read temperature of thermometers (conversion %u ms)\n", CONVERSION_MS);
        printf("  -s MS  strong pull-up during conversion (parasite power), e.g. -s 750\n");
}

//==============================================================================
/**
 * @brief  Find family.
 *
 * @param  code         family code
 *
 * @return Family or NULL.
 */
//==============================================================================
static const family_t *family(u8_t code)
{
        for (size_t i = 0; i < ARRAY_SIZE(FAMILY); i++) {
                if (FAMILY[i].code == code) {
                        return &FAMILY[i];
                }
        }
        return NULL;
}

//==============================================================================
/**
 * @brief  Read temperature of thermometer (conversion was started).
 *
 * @param  rom          ROM code
 * @param  temp         temperature [C * 10000]
 *
 * @return true on success.
 */
//==============================================================================
static bool read_temperature(const u8_t *rom, i32_t *temp)
{
        static const u8_t cmd = READ_SCRATCHPAD;
        u8_t sp[9];

        ONEWIRE_transfer_t tr = {
                .rom = rom,
                .tx = &cmd,
                .tx_len = 1,
                .rx = sp,
                .rx_len = sizeof(sp),
                .spu_ms = 0,
        };

        if ((ioctl(global->fd, IOCTL_ONEWIRE__TRANSFER, &tr) != 0) or
                (crc8_update_1wire(sp, 8, crc8_1wire_init) != sp[8])) {
                errno = EIO;
                return false;
        }

        i16_t raw = (i16_t)((sp[1] << 8) | sp[0]);

        if (rom[0] == 0x10) {
                /* DS18S20: 0.5 C, extended resolution from COUNT_REMAIN (16 per C) */
                *temp = (raw >> 1) * 10000 - 2500 + ((16 - sp[6]) * 10000) / 16;
        } else if (rom[0] == 0x3B) {
                /* MAX31850: 14 bit thermocouple temperature, 0.25 C, bits 0-1 flags */
                *temp = (raw >> 2) * 2500;
        } else {
                *temp = (i32_t)raw * 625; // 1/16 C
        }

        return true;
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        const char *dev = NULL;
        bool alarm = false;
        bool temps = false;
        long spu = 0;

        for (int i = 1; i < argc; i++) {
                if (isstreq(argv[i], "-a")) {
                        alarm = true;
                } else if (isstreq(argv[i], "-t")) {
                        temps = true;
                } else if (isstreq(argv[i], "-s") and (i + 1 < argc)) {
                        spu = atol(argv[++i]);
                } else if (isstreq(argv[i], "-h") or isstreq(argv[i], "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else if ((argv[i][0] != '-') and not dev) {
                        dev = argv[i];
                } else {
                        fprintf(stderr, "owscan: invalid option '%s' (-h: help)\n", argv[i]);
                        return EXIT_FAILURE;
                }
        }

        if (not dev) {
                print_help(argv[0]);
                return EXIT_FAILURE;
        }

        global->fd = open(dev, O_RDWR);
        if (global->fd < 0) {
                fprintf(stderr, "owscan: %s: %s\n", dev, strerror(errno));
                return EXIT_FAILURE;
        }

        int ret = EXIT_SUCCESS;

        ONEWIRE_search_t search;
        memset(&search, 0, sizeof(search));
        search.cmd = alarm ? ONEWIRE_SEARCH__ALARM : ONEWIRE_SEARCH__ALL;

        while (not search.last_device and (global->count < MAX_DEVICES)) {
                if (ioctl(global->fd, IOCTL_ONEWIRE__SEARCH, &search) != 0) {
                        /* no device: ENODEV (empty bus) */
                        if ((errno != ENODEV) and (errno != ENOENT)) {
                                fprintf(stderr, "owscan: search: %s\n", strerror(errno));
                                ret = EXIT_FAILURE;
                        }
                        break;
                }

                memcpy(global->rom[global->count++], search.rom, 8);
        }

        bool converted = false;
        if (temps and global->count) {
                /* conversion of all thermometers at once (SKIP ROM) */
                static const u8_t cmd = CONVERT_T;
                ONEWIRE_transfer_t tr = {
                        .rom = NULL,
                        .tx = &cmd,
                        .tx_len = 1,
                        .rx = NULL,
                        .rx_len = 0,
                        .spu_ms = spu,
                };

                if (ioctl(global->fd, IOCTL_ONEWIRE__TRANSFER, &tr) != 0) {
                        fprintf(stderr, "owscan: conversion: %s\n", strerror(errno));
                        ret = EXIT_FAILURE;
                } else {
                        if (spu < CONVERSION_MS) {
                                msleep(CONVERSION_MS - spu);
                        }
                        converted = true;
                }
        }

        for (int i = 0; i < global->count; i++) {
                const u8_t *r = global->rom[i];
                const family_t *f = family(r[0]);
                bool crc_ok = crc8_update_1wire(r, 7, crc8_1wire_init) == r[7];

                /* ROM in Linux w1 style: family-serial (serial MSB first) */
                printf("%02x-%02x%02x%02x%02x%02x%02x", r[0], r[6], r[5], r[4], r[3], r[2], r[1]);

                if (converted) {
                        i32_t t;
                        if (not f or not f->thermometer) {
                                printf("  %12s", "");
                        } else if (crc_ok and read_temperature(r, &t)) {
                                i32_t a = (t < 0) ? -t : t;
                                char v[16];
                                snprintf(v, sizeof(v), "%s%ld.%04ld", (t < 0) ? "-" : "", (long)(a / 10000),
                                        (long)(a % 10000));
                                printf("  %10s C", v);
                        } else {
                                printf("  %12s", "read error");
                                ret = EXIT_FAILURE;
                        }
                }

                printf("  %s", f ? f->name : "unknown family");

                if (not crc_ok) {
                        printf(" (CRC error)");
                        ret = EXIT_FAILURE;
                }

                printf("\n");
        }

        if (global->count == 0) {
                printf("no devices\n");
        }

        close(global->fd);

        return ret;
}

/*==============================================================================
  End of file
==============================================================================*/
