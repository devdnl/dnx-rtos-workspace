/*==============================================================================
File    logread.c

Author  Daniel Zorychta

Brief   Print the system log written by syslogd.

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
#include <unistd.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <dnx/misc.h>
#include <dnx/thread.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define DEFAULT_FILE       "/var/log/messages"
#define MAX_ROTATED        99
#define BUFFER_SIZE        512
#define FOLLOW_INTERVAL_MS 500
#define KEY_CHECK_MS       50
#define ETX                0x03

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
        char buf[BUFFER_SIZE];
        char path[128];
        const char *file;
        u32_t skip_lines; // lines not printed (option -n)
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(logread, STACK_DEPTH_LOW);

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
        printf("Usage: %s [-af] [-n N] [-F FILE]\n", name);
        printf("Print the system log written by syslogd.\n");
        printf("  -F FILE  log file (default " DEFAULT_FILE ")\n");
        printf("  -a       rotated files too (FILE.N ... FILE.0, oldest first)\n");
        printf("  -n N     only the last N lines\n");
        printf("  -f       print new messages until CTRL+C\n");
}

//==============================================================================
/**
 * @brief  Make path of rotated file.
 *
 * @param  n            number of file (-1: current file)
 *
 * @return Path (global buffer).
 */
//==============================================================================
static const char *file_path(int n)
{
        if (n < 0) {
                return global->file;
        }

        snprintf(global->path, sizeof(global->path), "%s.%d", global->file, n);
        return global->path;
}

//==============================================================================
/**
 * @brief  Count lines of file.
 *
 * @param  path         file path
 *
 * @return Number of lines.
 */
//==============================================================================
static u32_t count_lines(const char *path)
{
        u32_t lines = 0;

        FILE *f = fopen(path, "r");
        if (f) {
                size_t n;
                while ((n = fread(global->buf, 1, sizeof(global->buf), f)) > 0) {
                        for (size_t i = 0; i < n; i++) {
                                if (global->buf[i] == '\n') {
                                        lines++;
                                }
                        }
                }
                fclose(f);
        }

        return lines;
}

//==============================================================================
/**
 * @brief  Print file from offset (lines of global->skip_lines are skipped).
 *
 * @param  path         file path
 * @param  offset       start offset
 *
 * @return Offset of the end of printed data.
 */
//==============================================================================
static u64_t print_file(const char *path, u64_t offset)
{
        FILE *f = fopen(path, "r");
        if (not f) {
                return offset;
        }

        if (fseek(f, (int64_t)offset, SEEK_SET) == 0) {
                size_t n;
                while ((n = fread(global->buf, 1, sizeof(global->buf), f)) > 0) {
                        size_t start = 0;

                        while (global->skip_lines and (start < n)) {
                                char *nl = memchr(global->buf + start, '\n', n - start);
                                if (not nl) {
                                        start = n;
                                        break;
                                }
                                start = (nl - global->buf) + 1;
                                global->skip_lines--;
                        }

                        if (start < n) {
                                fwrite(global->buf + start, 1, n - start, stdout);
                        }

                        offset += n;
                }
        }

        fclose(f);
        fflush(stdout);

        return offset;
}

//==============================================================================
/**
 * @brief  Wait selected time, check CTRL+C and request of process finish.
 *
 * @param  ms           time
 *
 * @return true if program should finish.
 */
//==============================================================================
static bool wait_interrupt(u32_t ms)
{
        for (u32_t t = 0; t < ms; t += KEY_CHECK_MS) {
                if (process_is_terminate_requested()) {
                        return true;
                }

                clearerr(stdin);
                if (getchar() == ETX) {
                        return true;
                }

                msleep(KEY_CHECK_MS);
        }

        return false;
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        bool all = false;
        bool follow = false;
        long last = -1;

        global->file = DEFAULT_FILE;

        for (int i = 1; i < argc; i++) {
                const char *a = argv[i];

                if (isstreq(a, "-a")) {
                        all = true;
                } else if (isstreq(a, "-f")) {
                        follow = true;
                } else if (isstreq(a, "-af") or isstreq(a, "-fa")) {
                        all = true;
                        follow = true;
                } else if (isstreq(a, "-n") and (i + 1 < argc)) {
                        last = atol(argv[++i]);
                } else if (isstreq(a, "-F") and (i + 1 < argc)) {
                        global->file = argv[++i];
                } else if (isstreq(a, "-h") or isstreq(a, "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else {
                        fprintf(stderr, "logread: invalid option '%s' (-h: help)\n", a);
                        return EXIT_FAILURE;
                }
        }

        struct stat st;
        if (stat(global->file, &st) != 0) {
                fprintf(stderr, "logread: %s: %s\n", global->file, strerror(errno));
                return EXIT_FAILURE;
        }

        /* the oldest rotated file */
        int first = -1;
        if (all) {
                for (int n = 0; n <= MAX_ROTATED; n++) {
                        if (stat(file_path(n), &st) != 0) {
                                break;
                        }
                        first = n;
                }
        }

        if (last >= 0) {
                u32_t total = 0;
                for (int n = first; n >= -1; n--) {
                        total += count_lines(file_path(n));
                }
                global->skip_lines = (total > (u32_t)last) ? (total - last) : 0;
        }

        for (int n = first; n >= 0; n--) {
                print_file(file_path(n), 0);
        }

        u64_t offset = print_file(global->file, 0);

        if (follow) {
                ioctl(fileno(stdin), IOCTL_VFS__NON_BLOCKING_RD_MODE);

                while (not wait_interrupt(FOLLOW_INTERVAL_MS)) {
                        if (stat(global->file, &st) != 0) {
                                continue;
                        }

                        if ((u64_t)st.st_size < offset) {
                                /* file rotated: rest of previous file is FILE.0 */
                                print_file(file_path(0), offset);
                                offset = 0;
                        }

                        if ((u64_t)st.st_size > offset) {
                                offset = print_file(global->file, offset);
                        }
                }

                ioctl(fileno(stdin), IOCTL_VFS__DEFAULT_RD_MODE);
        }

        return EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
