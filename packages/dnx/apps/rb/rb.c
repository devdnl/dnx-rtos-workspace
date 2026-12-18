/*==============================================================================
File    rb.c

Author  Daniel Zorychta

Brief   Receive files by YMODEM (batch) or XMODEM protocol.

        Files are received through the terminal of the program (e.g. minicom:
        send by YMODEM) or through a serial device (-d). YMODEM: names and
        sizes of files are in block 0, files are written in the current
        directory (or -C DIR). XMODEM (-x FILE): one file, CRC16 (fallback to
        checksum), file contains also padding of the last block (0x1A).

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
#include <sys/stat.h>
#include <dnx/misc.h>
#include "ymodem.h" // packages/dnx/apps/sb

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define START_TIMEOUT_MS 60000 //!< waiting for sender
#define START_RETRY_MS   3000  //!< 'C' repeated
#define BLOCK_TIMEOUT_MS 10000 //!< next block
#define BYTE_TIMEOUT_MS  1000  //!< bytes of block
#define BLOCK_SIZE       1024

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
typedef enum {
        RES_OK,
        RES_CANCEL, //!< canceled by sender
        RES_TIMEOUT,
        RES_ERROR,
} result_t;

typedef enum {
        BLK_DATA, //!< valid block
        BLK_EOT,  //!< end of file
        BLK_CAN,  //!< canceled
        BLK_BAD,  //!< damaged block or timeout
        BLK_NONE, //!< nothing received
} block_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        ym_port_t port;
        u8_t block[BLOCK_SIZE + 2];
        char path[128];
        size_t block_size;
        u8_t seq;
        bool crc;
        bool overwrite;
        const char *dir;
        const char *error;
        u32_t files;
        u64_t bytes;
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(rb, STACK_DEPTH_LOW);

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
        printf("Usage: %s [-y] [-C DIR] [-d DEV] [-x FILE]\n", name);
        printf("Receive files by YMODEM (XMODEM: -x) through the terminal or serial device.\n");
        printf("  -d DEV   serial device (default: terminal of the program, e.g. minicom)\n");
        printf("  -C DIR   directory of received files (default: current)\n");
        printf("  -y       overwrite existing files\n");
        printf("  -x FILE  XMODEM: receive one file to FILE\n");
        printf("Transfer is canceled by the sender or by CTRL+X pressed twice.\n");
}

//==============================================================================
/**
 * @brief  Receive block.
 *
 * @param  timeout_ms   timeout of the first byte
 *
 * @return Type of received block (data in global->block, size in
 *         global->block_size, number in global->seq).
 */
//==============================================================================
static block_t receive_block(u32_t timeout_ms)
{
        int c = ym_getc(&global->port, timeout_ms);

        switch (c) {
        case YM_SOH:
                global->block_size = 128;
                break;
        case YM_STX:
                global->block_size = 1024;
                break;
        case YM_EOT:
                return BLK_EOT;
        case YM_CAN:
                return (ym_getc(&global->port, BYTE_TIMEOUT_MS) == YM_CAN) ? BLK_CAN : BLK_BAD;
        case -1:
                return BLK_NONE;
        default:
                return BLK_BAD;
        }

        u8_t hdr[2];
        size_t len = global->block_size + (global->crc ? 2 : 1);

        if (not ym_read(&global->port, hdr, 2, BYTE_TIMEOUT_MS) or
                not ym_read(&global->port, global->block, len, BYTE_TIMEOUT_MS)) {
                return BLK_BAD;
        }

        if ((u8_t)(hdr[0] ^ hdr[1]) != 0xFF) {
                return BLK_BAD;
        }

        if (global->crc) {
                u16_t crc = ym_crc(global->block, global->block_size);
                if ((global->block[global->block_size] != (crc >> 8)) or
                        (global->block[global->block_size + 1] != (crc & 0xFF))) {
                        return BLK_BAD;
                }
        } else {
                u8_t sum = 0;
                for (size_t i = 0; i < global->block_size; i++) {
                        sum += global->block[i];
                }
                if (global->block[global->block_size] != sum) {
                        return BLK_BAD;
                }
        }

        global->seq = hdr[0];

        return BLK_DATA;
}

//==============================================================================
/**
 * @brief  Request block 0 or the first block by 'C' (or NAK) repeated.
 *
 * @param  timeout_ms   total timeout
 * @param  xmodem       XMODEM: fallback to checksum after 3 requests
 *
 * @return Received block.
 */
//==============================================================================
static block_t request_start(u32_t timeout_ms, bool xmodem)
{
        u32_t t0 = get_uptime_ms();

        for (int n = 0; ((u32_t)get_uptime_ms() - t0) < timeout_ms; n++) {
                if (process_is_terminate_requested()) {
                        return BLK_CAN;
                }

                global->crc = not xmodem or (n < 3) or (n & 1);
                ym_putc(&global->port, global->crc ? YM_CRC : YM_NAK);

                block_t b = receive_block(START_RETRY_MS);
                if (b == BLK_BAD) {
                        ym_purge(&global->port, 100);
                }

                if ((b != BLK_NONE) and (b != BLK_BAD)) {
                        return b;
                }
        }

        return BLK_NONE;
}

//==============================================================================
/**
 * @brief  Receive data blocks of file (the first block can be already received).
 *
 * @param  f            file
 * @param  size         file size (0: unknown, whole blocks are written)
 * @param  first        first block (BLK_NONE: not received yet)
 *
 * @return Result.
 */
//==============================================================================
static result_t receive_data(FILE *f, u64_t size, block_t first)
{
        u8_t expected = 1;
        u64_t written = 0;
        int errors = 0;
        bool eot_nak = false;
        block_t b = first;

        for (;;) {
                if (b == BLK_NONE) {
                        b = receive_block(BLOCK_TIMEOUT_MS);
                }

                if (b == BLK_DATA) {
                        if (global->seq == expected) {
                                size_t n = global->block_size;
                                if (size and ((written + n) > size)) {
                                        n = (written < size) ? (size - written) : 0;
                                }

                                if (n and (fwrite(global->block, 1, n, f) != n)) {
                                        global->error = strerror(errno);
                                        return RES_ERROR;
                                }

                                written += n;
                                expected++;
                                errors = 0;
                                ym_putc(&global->port, YM_ACK);

                        } else if (global->seq == (u8_t)(expected - 1)) {
                                /* repeated block (ACK lost) */
                                ym_putc(&global->port, YM_ACK);

                        } else {
                                global->error = "wrong block number";
                                return RES_ERROR;
                        }

                } else if (b == BLK_EOT) {
                        /* the first EOT is rejected (protection against damaged EOT) */
                        if (not eot_nak) {
                                eot_nak = true;
                                ym_putc(&global->port, YM_NAK);
                        } else {
                                ym_putc(&global->port, YM_ACK);
                                global->bytes += written;
                                return RES_OK;
                        }

                } else if (b == BLK_CAN) {
                        return RES_CANCEL;

                } else {
                        if (process_is_terminate_requested()) {
                                return RES_CANCEL;
                        }
                        if (++errors > YM_RETRIES) {
                                return RES_TIMEOUT;
                        }
                        ym_purge(&global->port, 100);
                        ym_putc(&global->port, YM_NAK);
                }

                b = BLK_NONE;
        }
}

//==============================================================================
/**
 * @brief  Open output file.
 *
 * @param  name         file name or path
 *
 * @return File or NULL (global->error set).
 */
//==============================================================================
static FILE *open_output(const char *name)
{
        if (global->dir) {
                snprintf(global->path, sizeof(global->path), "%s/%s", global->dir, name);
        } else {
                strlcpy(global->path, name, sizeof(global->path));
        }

        struct stat st;
        if (not global->overwrite and (stat(global->path, &st) == 0)) {
                global->error = "file exists (-y: overwrite)";
                return NULL;
        }

        FILE *f = fopen(global->path, "w");
        if (not f) {
                global->error = strerror(errno);
        }

        return f;
}

//==============================================================================
/**
 * @brief  Receive YMODEM batch.
 *
 * @return Result.
 */
//==============================================================================
static result_t receive_ymodem(void)
{
        u32_t timeout = START_TIMEOUT_MS;

        for (;;) {
                block_t b = request_start(timeout, false);
                timeout = BLOCK_TIMEOUT_MS;

                if (b == BLK_CAN) {
                        return RES_CANCEL;
                } else if (b != BLK_DATA) {
                        return RES_TIMEOUT;
                }

                if (global->seq != 0) {
                        global->error = "block 0 expected";
                        return RES_ERROR;
                }

                /* empty name: end of batch */
                const char *name = (const char *)global->block;
                if (name[0] == '\0') {
                        ym_putc(&global->port, YM_ACK);
                        return RES_OK;
                }

                global->block[global->block_size - 1] = '\0';
                u64_t size = strtoull(name + strlen(name) + 1, NULL, 10);

                /* only name of file is used (no directories) */
                const char *base = strrchr(name, '/');
                base = base ? base + 1 : name;
                if ((base[0] == '\0') or isstreq(base, ".") or isstreq(base, "..")) {
                        global->error = "invalid file name";
                        return RES_ERROR;
                }

                strlcpy(global->path, base, sizeof(global->path));
                char *fname = strdup(global->path);
                if (not fname) {
                        return RES_ERROR;
                }

                FILE *f = open_output(fname);
                free(fname);
                if (not f) {
                        return RES_ERROR;
                }

                ym_putc(&global->port, YM_ACK);

                /* data requested by 'C' */
                b = request_start(BLOCK_TIMEOUT_MS, false);

                result_t res;
                if ((b == BLK_DATA) or (b == BLK_EOT)) {
                        res = receive_data(f, size, b);
                } else {
                        res = (b == BLK_CAN) ? RES_CANCEL : RES_TIMEOUT;
                }

                if (fclose(f) != 0) {
                        res = RES_ERROR;
                        global->error = strerror(errno);
                }

                if (res != RES_OK) {
                        return res;
                }

                global->files++;
        }
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        const char *dev = NULL;
        const char *xfile = NULL;

        for (int i = 1; i < argc; i++) {
                const char *a = argv[i];

                if (isstreq(a, "-x") and (i + 1 < argc)) {
                        xfile = argv[++i];
                } else if (isstreq(a, "-d") and (i + 1 < argc)) {
                        dev = argv[++i];
                } else if (isstreq(a, "-C") and (i + 1 < argc)) {
                        global->dir = argv[++i];
                } else if (isstreq(a, "-y")) {
                        global->overwrite = true;
                } else if (isstreq(a, "-h") or isstreq(a, "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else {
                        fprintf(stderr, "rb: invalid option '%s' (-h: help)\n", a);
                        return EXIT_FAILURE;
                }
        }

        FILE *xf = NULL;
        if (xfile) {
                xf = open_output(xfile);
                if (not xf) {
                        fprintf(stderr, "rb: %s: %s\n", xfile, global->error);
                        return EXIT_FAILURE;
                }
        }

        if (not dev) {
                printf("rb: waiting for %s sender, CTRL+X CTRL+X cancels\n", xfile ? "XMODEM" : "YMODEM");
        }

        if (not ym_open(&global->port, dev)) {
                fprintf(stderr, "rb: %s: %s\n", dev, strerror(errno));
                if (xf) {
                        fclose(xf);
                }
                return EXIT_FAILURE;
        }

        result_t res;

        if (xf) {
                block_t b = request_start(START_TIMEOUT_MS, true);
                if ((b == BLK_DATA) or (b == BLK_EOT)) {
                        res = receive_data(xf, 0, b);
                } else {
                        res = (b == BLK_CAN) ? RES_CANCEL : RES_TIMEOUT;
                }

                if (fclose(xf) != 0) {
                        res = RES_ERROR;
                        global->error = strerror(errno);
                }

                if (res == RES_OK) {
                        global->files++;
                }
        } else {
                res = receive_ymodem();
        }

        if ((res != RES_OK) and (res != RES_CANCEL)) {
                ym_cancel(&global->port);
        }

        ym_purge(&global->port, 200);
        ym_close(&global->port);

        if (res == RES_OK) {
                printf("\nrb: %lu file(s), %llu bytes received\n", (unsigned long)global->files,
                        (unsigned long long)global->bytes);
                return EXIT_SUCCESS;
        }

        static const char *const REASON[] = {"", "canceled", "timeout", "error"};
        fprintf(stderr, "\nrb: %s\n", (res == RES_ERROR) and global->error ? global->error : REASON[res]);

        return EXIT_FAILURE;
}

/*==============================================================================
  End of file
==============================================================================*/
