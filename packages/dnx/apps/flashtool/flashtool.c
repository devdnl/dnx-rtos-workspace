/*==============================================================================
File    flashtool.c

Author  Daniel Zorychta

Brief   Flash memory tool: information, read to file, write from file with
        verification, erase, blank check, CRC32 and dump of memory range.

        Works with NOR flash memories (NORFLASH driver: JEDEC ID, sector size)
        and other block devices or files. Erase writes 0xFF bytes: the NORFLASH
        driver erases sectors when the data cannot be programmed without erase.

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
#include <sys/stat.h>
#include <dnx/misc.h>
#include <dnx/os.h>
#include <crc.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define BUFFER_SIZE 4096

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
typedef enum {
        CMD_INFO,
        CMD_READ,
        CMD_WRITE,
        CMD_VERIFY,
        CMD_ERASE,
        CMD_BLANK,
        CMD_CRC,
        CMD_DUMP,
} cmd_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        u8_t *buf;
        u8_t *buf2;
        int fd;
        u64_t size;   // device size
        u32_t sector; // erase sector size (0: unknown)
        NORFLASH_info_t info;
        bool nor;
};

static const char *const COMMAND[] = {"info", "read", "write", "verify", "erase", "blank", "crc", "dump"};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(flashtool, STACK_DEPTH_LOW);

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
        printf("Usage: %s DEVICE COMMAND [ARGS]\n", name);
        printf("Flash memory tool (NORFLASH devices, other block devices and files).\n");
        printf("  info                     memory information\n");
        printf("  read OFFSET LENGTH FILE  read range to FILE\n");
        printf("  write OFFSET FILE        write FILE and verify\n");
        printf("  verify OFFSET FILE       compare memory with FILE\n");
        printf("  erase OFFSET LENGTH      erase range (0xFF)\n");
        printf("  blank OFFSET LENGTH      check that range is erased\n");
        printf("  crc OFFSET LENGTH        CRC32 of range (as crc32 of zlib)\n");
        printf("  dump OFFSET LENGTH       hex dump of range\n");
        printf("OFFSET and LENGTH: numbers with suffix k, M, LENGTH 'all': to the end.\n");
}

//==============================================================================
/**
 * @brief  Parse number with suffix k or M.
 *
 * @param  str          string
 * @param  value        result
 *
 * @return true on success.
 */
//==============================================================================
static bool parse_number(const char *str, u64_t *value)
{
        char *end;
        errno = 0;
        *value = strtoull(str, &end, 0);
        if ((end == str) or errno) {
                return false;
        }
        if ((*end == 'k') or (*end == 'K')) {
                *value *= 1024;
                end++;
        } else if ((*end == 'm') or (*end == 'M')) {
                *value *= 1024 * 1024;
                end++;
        }
        return *end == '\0';
}

//==============================================================================
/**
 * @brief  Check range of memory.
 *
 * @param  offset       offset
 * @param  len          length string ("all": to the end)
 * @param  length       result length
 *
 * @return true when range is valid.
 */
//==============================================================================
static bool get_range(u64_t offset, const char *len, u64_t *length)
{
        if (isstreq(len, "all")) {
                *length = (global->size > offset) ? (global->size - offset) : 0;
        } else if (not parse_number(len, length)) {
                fprintf(stderr, "flashtool: invalid length '%s'\n", len);
                return false;
        }

        if (global->size and ((offset > global->size) or (*length > (global->size - offset)))) {
                fprintf(stderr, "flashtool: range exceeds memory size (%llu bytes)\n",
                        (unsigned long long)global->size);
                return false;
        }

        return true;
}

//==============================================================================
/**
 * @brief  Read block of memory.
 *
 * @param  offset       offset
 * @param  buf          buffer
 * @param  len          length
 *
 * @return true on success.
 */
//==============================================================================
static bool mem_read(u64_t offset, void *buf, size_t len)
{
        if ((lseek64(global->fd, offset, SEEK_SET) < 0) or (read(global->fd, buf, len) != (ssize_t)len)) {
                fprintf(stderr, "flashtool: read at 0x%llx: %s\n", (unsigned long long)offset,
                        errno ? strerror(errno) : "end of device");
                return false;
        }
        return true;
}

//==============================================================================
/**
 * @brief  Write block of memory.
 *
 * @param  offset       offset
 * @param  buf          data
 * @param  len          length
 *
 * @return true on success.
 */
//==============================================================================
static bool mem_write(u64_t offset, const void *buf, size_t len)
{
        if ((lseek64(global->fd, offset, SEEK_SET) < 0) or (write(global->fd, buf, len) != (ssize_t)len)) {
                fprintf(stderr, "flashtool: write at 0x%llx: %s\n", (unsigned long long)offset,
                        errno ? strerror(errno) : "end of device");
                return false;
        }
        return true;
}

//==============================================================================
/**
 * @brief  Print result of operation with speed.
 *
 * @param  what         operation
 * @param  bytes        number of bytes
 * @param  t0           start time
 */
//==============================================================================
static void print_done(const char *what, u64_t bytes, u32_t t0)
{
        u32_t dt = (u32_t)get_uptime_ms() - t0;
        u32_t kbs = (u32_t)((bytes * 1000) / (dt ? dt : 1) / 1024);
        printf("%s: %llu bytes, %lu.%03lu s, %lu KiB/s\n", what, (unsigned long long)bytes,
                (unsigned long)(dt / 1000), (unsigned long)(dt % 1000), (unsigned long)kbs);
}

//==============================================================================
/**
 * @brief  Compare memory with file.
 *
 * @param  offset       offset
 * @param  path         file
 * @param  len          length of file
 *
 * @return true when equal.
 */
//==============================================================================
static bool compare(u64_t offset, FILE *f, u64_t len)
{
        rewind(f);

        for (u64_t done = 0; done < len;) {
                size_t n = min((u64_t)BUFFER_SIZE, len - done);

                if (fread(global->buf2, 1, n, f) != n) {
                        fprintf(stderr, "flashtool: file read error\n");
                        return false;
                }

                if (not mem_read(offset + done, global->buf, n)) {
                        return false;
                }

                if (memcmp(global->buf, global->buf2, n) != 0) {
                        for (size_t i = 0; i < n; i++) {
                                if (global->buf[i] != global->buf2[i]) {
                                        printf("verify: difference at 0x%llx: memory 0x%02x, file 0x%02x\n",
                                                (unsigned long long)(offset + done + i), global->buf[i],
                                                global->buf2[i]);
                                        break;
                                }
                        }
                        return false;
                }

                done += n;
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
        if ((argc >= 2) and (isstreq(argv[1], "-h") or isstreq(argv[1], "--help"))) {
                print_help(argv[0]);
                return EXIT_SUCCESS;
        }

        if (argc < 3) {
                print_help(argv[0]);
                return EXIT_FAILURE;
        }

        int cmd = -1;
        for (size_t i = 0; i < ARRAY_SIZE(COMMAND); i++) {
                if (isstreq(argv[2], COMMAND[i])) {
                        cmd = i;
                }
        }

        static const u8_t NARGS[] = {0, 3, 2, 2, 2, 2, 2, 2};
        if ((cmd < 0) or ((argc - 3) != NARGS[cmd])) {
                fprintf(stderr, "flashtool: invalid command or arguments (-h: help)\n");
                return EXIT_FAILURE;
        }

        u64_t offset = 0;
        if ((cmd != CMD_INFO) and not parse_number(argv[3], &offset)) {
                fprintf(stderr, "flashtool: invalid offset '%s'\n", argv[3]);
                return EXIT_FAILURE;
        }

        bool rw = (cmd == CMD_WRITE) or (cmd == CMD_ERASE);
        global->fd = open(argv[1], rw ? O_RDWR : O_RDONLY);
        if (global->fd < 0) {
                fprintf(stderr, "flashtool: %s: %s\n", argv[1], strerror(errno));
                return EXIT_FAILURE;
        }

        /* buffers for DMA of block devices (cache line aligned) */
        long line = sysconf(_SC_LEVEL1_DCACHE_LINESIZE);
        size_t align = max((size_t)((line > 0) ? line : 0), sizeof(void *));
        if ((posix_memalign((void **)&global->buf, align, BUFFER_SIZE) != 0) or
                (posix_memalign((void **)&global->buf2, align, BUFFER_SIZE) != 0)) {
                fprintf(stderr, "flashtool: %s\n", strerror(ENOMEM));
                free(global->buf);
                close(global->fd);
                return EXIT_FAILURE;
        }

        global->nor = ioctl(global->fd, IOCTL_NORFLASH__GET_INFO, &global->info) == 0;
        if (global->nor) {
                global->size = global->info.size;
                global->sector = global->info.sector_size;
        } else {
                struct stat st;
                if (fstat(global->fd, &st) == 0) {
                        global->size = st.st_size;
                }
        }

        int ret = EXIT_SUCCESS;
        u64_t length = 0;
        u32_t t0 = get_uptime_ms();

        switch (cmd) {
        case CMD_INFO:
                if (global->nor) {
                        printf("JEDEC ID     : %02X %02X %02X\n", global->info.jedec_id[0],
                                global->info.jedec_id[1], global->info.jedec_id[2]);
                        printf("Parameters   : %s\n", global->info.sfdp ? "SFDP" : "JEDEC ID capacity");
                        printf("Address bytes: %u\n", global->info.addr_bytes);
                        printf("Sector size  : %lu\n", (unsigned long)global->info.sector_size);
                        printf("Erases       : %lu (from configuration)\n",
                                (unsigned long)global->info.erase_count);
                }
                printf("Size         : %llu bytes (%llu KiB)\n", (unsigned long long)global->size,
                        (unsigned long long)(global->size / 1024));
                break;

        case CMD_READ: {
                if (not get_range(offset, argv[4], &length)) {
                        ret = EXIT_FAILURE;
                        break;
                }

                FILE *f = fopen(argv[5], "w");
                if (not f) {
                        fprintf(stderr, "flashtool: %s: %s\n", argv[5], strerror(errno));
                        ret = EXIT_FAILURE;
                        break;
                }

                for (u64_t done = 0; done < length;) {
                        size_t n = min((u64_t)BUFFER_SIZE, length - done);
                        if (not mem_read(offset + done, global->buf, n)) {
                                ret = EXIT_FAILURE;
                                break;
                        }
                        if (fwrite(global->buf, 1, n, f) != n) {
                                fprintf(stderr, "flashtool: %s: %s\n", argv[5], strerror(errno));
                                ret = EXIT_FAILURE;
                                break;
                        }
                        done += n;
                }

                if (fclose(f) != 0) {
                        ret = EXIT_FAILURE;
                }

                if (ret == EXIT_SUCCESS) {
                        print_done("read", length, t0);
                }
                break;
        }

        case CMD_WRITE:
        case CMD_VERIFY: {
                FILE *f = fopen(argv[4], "r");
                struct stat st;
                if (not f or (fstat(fileno(f), &st) != 0)) {
                        fprintf(stderr, "flashtool: %s: %s\n", argv[4], strerror(errno));
                        if (f) {
                                fclose(f);
                        }
                        ret = EXIT_FAILURE;
                        break;
                }

                length = st.st_size;
                if (global->size and ((offset > global->size) or (length > (global->size - offset)))) {
                        fprintf(stderr, "flashtool: file does not fit in memory\n");
                        fclose(f);
                        ret = EXIT_FAILURE;
                        break;
                }

                if (cmd == CMD_WRITE) {
                        for (u64_t done = 0; done < length;) {
                                size_t n = min((u64_t)BUFFER_SIZE, length - done);
                                if (fread(global->buf, 1, n, f) != n) {
                                        fprintf(stderr, "flashtool: %s: read error\n", argv[4]);
                                        ret = EXIT_FAILURE;
                                        break;
                                }
                                if (not mem_write(offset + done, global->buf, n)) {
                                        ret = EXIT_FAILURE;
                                        break;
                                }
                                done += n;
                        }

                        if (ret == EXIT_SUCCESS) {
                                sync();
                                print_done("write", length, t0);
                                t0 = get_uptime_ms();
                        }
                }

                if (ret == EXIT_SUCCESS) {
                        if (compare(offset, f, length)) {
                                print_done("verify", length, t0);
                        } else {
                                printf("verify: FAILED\n");
                                ret = EXIT_FAILURE;
                        }
                }

                fclose(f);
                break;
        }

        case CMD_ERASE:
                if (not get_range(offset, argv[4], &length)) {
                        ret = EXIT_FAILURE;
                        break;
                }

                if (global->sector and ((offset % global->sector) or (length % global->sector))) {
                        printf("erase: range is not aligned to sector (%lu bytes): other data of sectors is "
                               "kept\n",
                                (unsigned long)global->sector);
                }

                memset(global->buf, 0xFF, BUFFER_SIZE);
                for (u64_t done = 0; done < length;) {
                        size_t n = min((u64_t)BUFFER_SIZE, length - done);
                        if (not mem_write(offset + done, global->buf, n)) {
                                ret = EXIT_FAILURE;
                                break;
                        }
                        done += n;
                }

                if (ret == EXIT_SUCCESS) {
                        sync();
                        print_done("erase", length, t0);
                }
                break;

        case CMD_BLANK:
        case CMD_CRC:
        case CMD_DUMP: {
                if (not get_range(offset, argv[4], &length)) {
                        ret = EXIT_FAILURE;
                        break;
                }

                u32_t crc = 0;
                bool blank = true;

                for (u64_t done = 0; done < length;) {
                        size_t n = min((u64_t)BUFFER_SIZE, length - done);
                        if (not mem_read(offset + done, global->buf, n)) {
                                ret = EXIT_FAILURE;
                                break;
                        }

                        if (cmd == CMD_CRC) {
                                crc = crc32_update(global->buf, n, ~crc);

                        } else if (cmd == CMD_BLANK) {
                                for (size_t i = 0; i < n; i++) {
                                        if (global->buf[i] != 0xFF) {
                                                printf("blank: not erased at 0x%llx (0x%02x)\n",
                                                        (unsigned long long)(offset + done + i),
                                                        global->buf[i]);
                                                blank = false;
                                                break;
                                        }
                                }
                                if (not blank) {
                                        break;
                                }

                        } else {
                                for (size_t i = 0; i < n; i += 16) {
                                        printf("%08llx ", (unsigned long long)(offset + done + i));
                                        for (size_t k = 0; k < 16; k++) {
                                                if (i + k < n) {
                                                        printf(" %02x", global->buf[i + k]);
                                                } else {
                                                        printf("   ");
                                                }
                                        }
                                        printf("  |");
                                        for (size_t k = 0; (k < 16) and (i + k < n); k++) {
                                                u8_t c = global->buf[i + k];
                                                putchar(isprint(c) ? c : '.');
                                        }
                                        printf("|\n");
                                }
                        }

                        done += n;
                }

                if (ret == EXIT_SUCCESS) {
                        if (cmd == CMD_CRC) {
                                printf("0x%08lx\n", (unsigned long)crc);
                        } else if (cmd == CMD_BLANK) {
                                if (blank) {
                                        printf("blank: %llu bytes erased\n", (unsigned long long)length);
                                } else {
                                        ret = EXIT_FAILURE;
                                }
                        }
                }
                break;
        }
        }

        free(global->buf);
        free(global->buf2);
        close(global->fd);

        return ret;
}

/*==============================================================================
  End of file
==============================================================================*/
