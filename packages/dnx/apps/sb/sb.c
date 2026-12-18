/*==============================================================================
File    sb.c

Author  Daniel Zorychta

Brief   Send files by YMODEM (batch) or XMODEM protocol.

        Files are sent through the terminal of the program (e.g. minicom:
        receive by YMODEM) or through a serial device (-d). YMODEM: block 0
        with name and size of each file, 1024 byte blocks with CRC16 (the
        last part of file in 128 byte blocks), empty block 0 ends the batch.
        XMODEM (-x): one file, CRC16 or checksum (selected by the receiver),
        128 byte blocks (-k: 1024).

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
#include "ymodem.h"

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define START_TIMEOUT_MS 60000 //!< waiting for receiver
#define ACK_TIMEOUT_MS   10000
#define FINAL_TIMEOUT_MS 3000 //!< answer to the last block or EOT (receiver can finish at once)
#define BLOCK_SIZE       1024

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
typedef enum {
        RES_OK,
        RES_CANCEL, //!< canceled by receiver
        RES_TIMEOUT,
        RES_ERROR,
} result_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        ym_port_t port;
        u8_t block[3 + BLOCK_SIZE + 2];
        bool xmodem;
        bool xmodem_1k;
        bool crc; // receiver requested CRC (otherwise checksum)
        bool verbose;
        const char *error;
        u32_t files;
        u64_t bytes;
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(sb, STACK_DEPTH_LOW);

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
        printf("Usage: %s [-x [-k]] [-d DEV] FILE...\n", name);
        printf("Send files by YMODEM (XMODEM: -x) through the terminal or serial device.\n");
        printf("  -d DEV  serial device (default: terminal of the program, e.g. minicom)\n");
        printf("  -x      XMODEM (one file, without name and size)\n");
        printf("  -k      XMODEM with 1024 byte blocks\n");
        printf("Transfer is canceled by the receiver or by CTRL+X pressed twice.\n");
}

//==============================================================================
/**
 * @brief  Wait for start request of receiver ('C' or NAK).
 *
 * @param  timeout_ms   timeout
 *
 * @return Result.
 */
//==============================================================================
static result_t wait_start(u32_t timeout_ms)
{
        int cancels = 0;
        u32_t t0 = get_uptime_ms();

        while (((u32_t)get_uptime_ms() - t0) < timeout_ms) {
                int c = ym_getc(&global->port, 1000);
                if (c == YM_CRC) {
                        global->crc = true;
                        return RES_OK;
                } else if ((c == YM_NAK) and global->xmodem) {
                        global->crc = false;
                        return RES_OK;
                } else if (c == YM_CAN) {
                        if (++cancels >= 2) {
                                return RES_CANCEL;
                        }
                } else if (c < 0) {
                        if (process_is_terminate_requested()) {
                                return RES_CANCEL;
                        }
                } else {
                        cancels = 0;
                }
        }

        return RES_TIMEOUT;
}

//==============================================================================
/**
 * @brief  Send block and wait for ACK (repeated on NAK).
 *
 * @param  seq          block number
 * @param  size         block size (128 or 1024)
 * @param  final        the last block of transfer: no answer means that the
 *                      receiver finished (ACK lost when receiver flushes line)
 *
 * @return Result.
 */
//==============================================================================
static result_t send_block(u8_t seq, size_t size, bool final)
{
        u8_t *b = global->block;
        b[0] = (size == 128) ? YM_SOH : YM_STX;
        b[1] = seq;
        b[2] = ~seq;

        size_t len = 3 + size;
        if (global->crc) {
                u16_t crc = ym_crc(&b[3], size);
                b[len++] = crc >> 8;
                b[len++] = crc & 0xFF;
        } else {
                u8_t sum = 0;
                for (size_t i = 0; i < size; i++) {
                        sum += b[3 + i];
                }
                b[len++] = sum;
        }

        for (int retry = 0; retry < YM_RETRIES; retry++) {
                if (not ym_write(&global->port, b, len)) {
                        return RES_ERROR;
                }

                int cancels = 0;
                for (;;) {
                        int c = ym_getc(&global->port, final ? FINAL_TIMEOUT_MS : ACK_TIMEOUT_MS);
                        if (c == YM_ACK) {
                                return RES_OK;
                        } else if ((c < 0) and final and not process_is_terminate_requested()) {
                                return RES_OK;
                        } else if (c == YM_CAN) {
                                if (++cancels >= 2) {
                                        return RES_CANCEL;
                                }
                                continue;
                        } else if ((c == YM_NAK) or (c < 0)) {
                                if ((c < 0) and process_is_terminate_requested()) {
                                        return RES_CANCEL;
                                }
                                break; // repeat block
                        }
                        /* other bytes (e.g. 'C' of receiver) are ignored */
                }
        }

        return RES_TIMEOUT;
}

//==============================================================================
/**
 * @brief  Send end of file and wait for ACK.
 *
 * @param  final        end of XMODEM transfer (receiver can finish at once)
 *
 * @return Result.
 */
//==============================================================================
static result_t send_eot(bool final)
{
        /* bytes received before (e.g. repeated requests of receiver) are dropped */
        ym_purge(&global->port, 20);

        bool nak = false;

        for (int retry = 0; retry < YM_RETRIES; retry++) {
                ym_putc(&global->port, YM_EOT);

                for (;;) {
                        int c = ym_getc(&global->port, final ? FINAL_TIMEOUT_MS : ACK_TIMEOUT_MS);
                        if (c == YM_ACK) {
                                return RES_OK;
                        } else if ((c < 0) and final and nak and not process_is_terminate_requested()) {
                                /* the second EOT sent: receiver finished (XMODEM) */
                                return RES_OK;
                        } else if (c == YM_CAN) {
                                return RES_CANCEL;
                        } else if ((c == YM_NAK) or (c < 0)) {
                                /* NAK: the first EOT is rejected by receiver (YMODEM), send again */
                                nak = nak or (c == YM_NAK) or final;
                                break;
                        }
                }
        }

        return RES_TIMEOUT;
}

//==============================================================================
/**
 * @brief  Send block 0 of YMODEM (file name and size, empty: end of batch).
 *
 * @param  name         file name (NULL: end of batch)
 * @param  st           file information
 *
 * @return Result.
 */
//==============================================================================
static result_t send_header(const char *name, const struct stat *st)
{
        memset(&global->block[3], 0, 128);

        if (name) {
                const char *base = strrchr(name, '/');
                base = base ? base + 1 : name;

                char *p = (char *)&global->block[3];
                strlcpy(p, base, 100);
                size_t n = strlen(p) + 1;
                snprintf(p + n, 128 - n, "%llu %llo %o", (unsigned long long)st->st_size,
                        (unsigned long long)st->st_mtime, (unsigned)(st->st_mode & 0777) | 0100000);
        }

        return send_block(0, 128, name == NULL);
}

//==============================================================================
/**
 * @brief  Send file.
 *
 * @param  path         file path
 *
 * @return Result.
 */
//==============================================================================
static result_t send_file(const char *path)
{
        struct stat st;
        if (stat(path, &st) != 0) {
                global->error = strerror(errno);
                return RES_ERROR;
        }

        FILE *f = fopen(path, "r");
        if (not f) {
                global->error = strerror(errno);
                return RES_ERROR;
        }

        result_t res = wait_start(START_TIMEOUT_MS);

        if ((res == RES_OK) and not global->xmodem) {
                res = send_header(path, &st);

                /* receiver requests data by 'C' */
                if (res == RES_OK) {
                        res = wait_start(ACK_TIMEOUT_MS);
                }
        }

        u8_t seq = 1;
        u64_t left = st.st_size;

        while ((res == RES_OK) and (left > 0)) {
                size_t size = BLOCK_SIZE;
                if (global->xmodem) {
                        size = global->xmodem_1k ? 1024 : 128;
                } else if (left <= 768) {
                        size = 128;
                }

                size_t n = fread(&global->block[3], 1, min((u64_t)size, left), f);
                if (n == 0) {
                        global->error = "read error";
                        res = RES_ERROR;
                        break;
                }

                /* the last block in 128 byte blocks: less padding */
                if ((n < size) and (size == 1024) and (n <= 128) and not global->xmodem) {
                        size = 128;
                }

                memset(&global->block[3 + n], YM_SUB, size - n);

                res = send_block(seq++, size, false);
                if (res == RES_OK) {
                        left -= n;
                        global->bytes += n;
                }
        }

        fclose(f);

        if (res == RES_OK) {
                res = send_eot(global->xmodem);
        }

        if (res == RES_OK) {
                global->files++;
        }

        return res;
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        const char *dev = NULL;
        int first = argc;

        for (int i = 1; i < argc; i++) {
                const char *a = argv[i];

                if (isstreq(a, "-x")) {
                        global->xmodem = true;
                } else if (isstreq(a, "-k")) {
                        global->xmodem_1k = true;
                } else if (isstreq(a, "-d") and (i + 1 < argc)) {
                        dev = argv[++i];
                } else if (isstreq(a, "-h") or isstreq(a, "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else if (a[0] == '-') {
                        fprintf(stderr, "sb: invalid option '%s' (-h: help)\n", a);
                        return EXIT_FAILURE;
                } else {
                        first = i;
                        break;
                }
        }

        int nfiles = argc - first;
        if ((nfiles == 0) or (global->xmodem and (nfiles != 1))) {
                fprintf(stderr, "sb: %s\n", global->xmodem ? "XMODEM sends exactly one file" : "no files");
                return EXIT_FAILURE;
        }

        /* files are checked before transfer (messages are not shown during transfer) */
        for (int i = first; i < argc; i++) {
                struct stat st;
                if (stat(argv[i], &st) != 0) {
                        fprintf(stderr, "sb: %s: %s\n", argv[i], strerror(errno));
                        return EXIT_FAILURE;
                }
                if (not S_ISREG(st.st_mode)) {
                        fprintf(stderr, "sb: %s: not a regular file\n", argv[i]);
                        return EXIT_FAILURE;
                }
        }

        if (not dev) {
                printf("sb: waiting for %s receiver, CTRL+X CTRL+X cancels\n",
                        global->xmodem ? "XMODEM" : "YMODEM");
        }

        if (not ym_open(&global->port, dev)) {
                fprintf(stderr, "sb: %s: %s\n", dev, strerror(errno));
                return EXIT_FAILURE;
        }

        result_t res = RES_OK;
        const char *failed = NULL;

        for (int i = first; (i < argc) and (res == RES_OK); i++) {
                res = send_file(argv[i]);
                if (res != RES_OK) {
                        failed = argv[i];
                }
        }

        if ((res == RES_OK) and not global->xmodem) {
                res = wait_start(ACK_TIMEOUT_MS);
                if (res == RES_OK) {
                        res = send_header(NULL, NULL);
                }
        }

        if ((res != RES_OK) and (res != RES_CANCEL)) {
                ym_cancel(&global->port);
        }

        ym_purge(&global->port, 200);
        ym_close(&global->port);

        if (res == RES_OK) {
                printf("\nsb: %lu file(s), %llu bytes sent\n", (unsigned long)global->files,
                        (unsigned long long)global->bytes);
                return EXIT_SUCCESS;
        }

        static const char *const REASON[] = {"", "canceled", "timeout", "error"};
        fprintf(stderr, "\nsb: %s: %s\n", failed ? failed : "end of batch",
                (res == RES_ERROR) and global->error ? global->error : REASON[res]);

        return EXIT_FAILURE;
}

/*==============================================================================
  End of file
==============================================================================*/
