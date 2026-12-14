/*==============================================================================
File    tail.c

Author  Daniel Zorychta

Brief   Output the last part of files.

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

        Option -f prints data appended to files until CTRL+C is pressed (or
        the process is asked to finish). File is checked every
        FOLLOW_INTERVAL_MS, truncated file is printed again from start.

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
#include <unistd.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <dnx/misc.h>
#include <dnx/os.h>
#include <dnx/thread.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define BUFFER_SIZE        1024
#define DEFAULT_LINES      10
#define FOLLOW_INTERVAL_MS 500
#define KEY_CHECK_MS       50

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
typedef struct {
        const char *path;
        u64_t offset; // followed data printed up to offset
        bool valid;   // file is followed
} follow_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        char buf[BUFFER_SIZE];
        u64_t count;
        bool bytes;
        bool from_start;
        bool follow;
        bool headers;
        const char *last_header;
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(tail, STACK_DEPTH_LOW);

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
        printf("Usage: %s [-f] [-n [+]LINES | -c [+]BYTES | -LINES] [FILE]...\n", name);
        printf("Print the last 10 lines of each FILE ('-' or no FILE: stdin).\n");
        printf("  -n N   last N lines (+N: from line N)\n");
        printf("  -c N   last N bytes (+N: from byte N)\n");
        printf("  -f     output appended data until CTRL+C\n");
}

//==============================================================================
/**
 * @brief  Print file name header (more files).
 *
 * @param  path         file path
 */
//==============================================================================
static void header(const char *path)
{
        if (global->headers and (global->last_header != path)) {
                printf("%s==> %s <==\n", global->last_header ? "\n" : "", path);
                global->last_header = path;
        }
}

//==============================================================================
/**
 * @brief  Copy data of file to stdout.
 *
 * @param  f            file
 * @param  printed      number of bytes printed (can be NULL)
 *
 * @return true on success.
 */
//==============================================================================
static bool copy_rest(FILE *f, u64_t *printed)
{
        size_t n;
        while ((n = fread(global->buf, 1, sizeof(global->buf), f)) > 0) {
                fwrite(global->buf, 1, n, stdout);
                if (printed) {
                        *printed += n;
                }
        }

        fflush(stdout);

        return not ferror(f);
}

//==============================================================================
/**
 * @brief  Find start of last lines in data.
 *
 * @param  data         data
 * @param  len          data length
 * @param  lines        number of lines
 * @param  found        all lines found (can be NULL)
 *
 * @return Offset of the first printed byte.
 */
//==============================================================================
static size_t last_lines(const char *data, size_t len, u64_t lines, bool *found)
{
        // new line character at the end of data does not start a new line
        size_t end = ((len > 0) and (data[len - 1] == '\n')) ? len - 1 : len;
        u64_t cnt = 0;

        for (size_t i = end; i > 0; i--) {
                if ((data[i - 1] == '\n') and (++cnt == lines)) {
                        if (found) {
                                *found = true;
                        }
                        return i;
                }
        }

        if (found) {
                *found = (lines == 0);
        }

        return (lines == 0) ? len : 0;
}

//==============================================================================
/**
 * @brief  Print data from given line or byte (+N).
 *
 * @param  f            file
 *
 * @return true on success.
 */
//==============================================================================
static bool tail_from_start(FILE *f, u64_t *printed)
{
        u64_t skip = (global->count > 0) ? global->count - 1 : 0;

        while (skip > 0) {
                size_t chunk = global->bytes ? (size_t)min((u64_t)sizeof(global->buf), skip)
                                             : sizeof(global->buf);
                size_t n = fread(global->buf, 1, chunk, f);
                if (n == 0) {
                        return not ferror(f);
                }

                if (global->bytes) {
                        skip -= n;
                        if (printed) {
                                *printed += n;
                        }
                        continue;
                }

                for (size_t i = 0; i < n; i++) {
                        if ((global->buf[i] == '\n') and (--skip == 0)) {
                                fwrite(&global->buf[i + 1], 1, n - i - 1, stdout);
                                break;
                        }
                }

                if (printed) {
                        *printed += n;
                }
        }

        return copy_rest(f, printed);
}

//==============================================================================
/**
 * @brief  Print last part of regular file (file is read from the end).
 *
 * @param  f            file
 * @param  size         file size
 *
 * @return true on success.
 */
//==============================================================================
static bool tail_seekable(FILE *f, u64_t size)
{
        u64_t start = 0;

        if (global->bytes) {
                start = (size > global->count) ? size - global->count : 0;

        } else if (global->count == 0) {
                start = size;

        } else {
                // blocks from the end: count new line characters
                u64_t pos = size;
                u64_t cnt = 0;
                bool last = true;

                while ((pos > 0) and (start == 0)) {
                        size_t chunk = (size_t)min(pos, (u64_t)sizeof(global->buf));
                        pos -= chunk;

                        if ((fseek(f, (int64_t)pos, SEEK_SET) != 0) or
                                (fread(global->buf, 1, chunk, f) != chunk)) {
                                return false;
                        }

                        for (size_t i = chunk; i > 0; i--) {
                                if (last) {
                                        // new line character at the end of file
                                        last = false;
                                        if (global->buf[i - 1] == '\n') {
                                                continue;
                                        }
                                }

                                if ((global->buf[i - 1] == '\n') and (++cnt == global->count)) {
                                        start = pos + i;
                                        break;
                                }
                        }
                }
        }

        if (fseek(f, (int64_t)start, SEEK_SET) != 0) {
                return false;
        }

        return copy_rest(f, NULL);
}

//==============================================================================
/**
 * @brief  Print last part of stream (pipe, terminal): last data are kept in
 *         memory.
 *
 * @param  f            stream
 *
 * @return true on success.
 */
//==============================================================================
static bool tail_stream(FILE *f)
{
        size_t cap = BUFFER_SIZE;
        size_t len = 0;
        char *data = malloc(cap);
        if (data == NULL) {
                errno = ENOMEM;
                return false;
        }

        bool ok = true;

        while (ok) {
                if (cap - len < BUFFER_SIZE) {
                        char *n = realloc(data, cap * 2);
                        if (n == NULL) {
                                errno = ENOMEM;
                                ok = false;
                                break;
                        }
                        data = n;
                        cap *= 2;
                }

                size_t n = fread(data + len, 1, BUFFER_SIZE, f);
                if (n == 0) {
                        ok = not ferror(f);
                        break;
                }
                len += n;

                // not needed data are removed
                size_t start = 0;
                if (global->bytes) {
                        start = (len > global->count) ? len - (size_t)global->count : 0;
                } else {
                        start = last_lines(data, len, global->count, NULL);
                }

                if (start > 0) {
                        memmove(data, data + start, len - start);
                        len -= start;
                }
        }

        if (ok) {
                fwrite(data, 1, len, stdout);
                fflush(stdout);
        }

        free(data);

        return ok;
}

//==============================================================================
/**
 * @brief  Print last part of file.
 *
 * @param  path         file path ('-': stdin)
 * @param  fl           follow state (can be NULL)
 *
 * @return true on success.
 */
//==============================================================================
static bool tail(const char *path, follow_t *fl)
{
        bool std = isstreq(path, "-");
        FILE *f = std ? stdin : fopen(path, "r");
        if (f == NULL) {
                fprintf(stderr, "tail: %s: %s\n", path, strerror(errno));
                return false;
        }

        header(path);

        struct stat st;
        bool regular = not std and (fstat(fileno(f), &st) == 0) and S_ISREG(st.st_mode);
        bool ok;

        if (global->from_start) {
                u64_t printed = 0;
                ok = tail_from_start(f, &printed);
        } else if (regular) {
                ok = tail_seekable(f, st.st_size);
        } else {
                ok = tail_stream(f);
        }

        if (fl and regular) {
                int64_t pos = ftell(f);
                fl->path = path;
                fl->offset = (pos > 0) ? (u64_t)pos : 0;
                fl->valid = ok;
        }

        if (not ok) {
                fprintf(stderr, "tail: %s: %s\n", path, strerror(errno ? errno : EIO));
        }

        if (not std) {
                fclose(f);
        }

        return ok;
}

//==============================================================================
/**
 * @brief  Print data appended to file.
 *
 * @param  fl           follow state
 */
//==============================================================================
static void follow_file(follow_t *fl)
{
        struct stat st;
        if (stat(fl->path, &st) != 0) {
                return;
        }

        if (st.st_size < fl->offset) {
                fprintf(stderr, "tail: %s: file truncated\n", fl->path);
                fl->offset = 0;
        }

        if (st.st_size == fl->offset) {
                return;
        }

        FILE *f = fopen(fl->path, "r");
        if (f == NULL) {
                return;
        }

        if (fseek(f, (int64_t)fl->offset, SEEK_SET) == 0) {
                header(fl->path);
                copy_rest(f, &fl->offset);
        }

        fclose(f);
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
 * @brief  Parse count ([+]N).
 *
 * @param  str          number
 *
 * @return true on success.
 */
//==============================================================================
static bool parse_count(const char *str)
{
        if (str == NULL) {
                return false;
        }

        global->from_start = (*str == '+');
        if (global->from_start) {
                str++;
        }

        if (not isdigit((unsigned char)*str)) {
                return false;
        }

        u64_t v = 0;
        for (; isdigit((unsigned char)*str); str++) {
                v = v * 10 + (*str - '0');
        }

        global->count = v;
        return (*str == '\0');
}

//==============================================================================
/**
 * @brief  Program main function.
 *
 * @param  argc         argument count
 * @param  argv         arguments
 *
 * @return EXIT_SUCCESS on success, EXIT_FAILURE on error.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        global->count = DEFAULT_LINES;
        int first = 1;

        for (; (first < argc) and (argv[first][0] == '-') and argv[first][1]; first++) {
                const char *arg = argv[first];

                if (isstreq(arg, "--")) {
                        first++;
                        break;
                } else if (isstreq(arg, "-h") or isstreq(arg, "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else if (isstreq(arg, "-f")) {
                        global->follow = true;
                } else if ((arg[1] == 'n') or (arg[1] == 'c')) {
                        global->bytes = (arg[1] == 'c');
                        const char *val = arg[2] ? &arg[2] : ((first + 1 < argc) ? argv[++first] : NULL);
                        if (not parse_count(val)) {
                                fprintf(stderr, "tail: invalid number '%s'\n", val ? val : "");
                                return EXIT_FAILURE;
                        }
                } else if (isdigit((unsigned char)arg[1]) and parse_count(&arg[1])) {
                        global->bytes = false;
                } else {
                        fprintf(stderr, "tail: invalid option '%s'\n", arg);
                        print_help(argv[0]);
                        return EXIT_FAILURE;
                }
        }

        int nfiles = argc - first;
        global->headers = (nfiles > 1);

        follow_t *fl = NULL;
        if (global->follow and (nfiles > 0)) {
                fl = calloc(nfiles, sizeof(follow_t));
                if (fl == NULL) {
                        fprintf(stderr, "tail: %s\n", strerror(ENOMEM));
                        return EXIT_FAILURE;
                }
        }

        bool ok = true;

        if (nfiles == 0) {
                ok = tail("-", NULL);
        }

        for (int i = 0; i < nfiles; i++) {
                ok = tail(argv[first + i], fl ? &fl[i] : NULL) and ok;
        }

        if (fl) {
                bool any = false;
                for (int i = 0; i < nfiles; i++) {
                        any = any or fl[i].valid;
                }

                if (any) {
                        ioctl(fileno(stdin), IOCTL_VFS__NON_BLOCKING_RD_MODE);

                        while (not wait_interrupt(FOLLOW_INTERVAL_MS)) {
                                for (int i = 0; i < nfiles; i++) {
                                        if (fl[i].valid) {
                                                follow_file(&fl[i]);
                                        }
                                }
                        }

                        ioctl(fileno(stdin), IOCTL_VFS__DEFAULT_RD_MODE);
                }

                free(fl);
        }

        return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

/*==============================================================================
  End of file
==============================================================================*/
