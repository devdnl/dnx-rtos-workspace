/*==============================================================================
File    head.c

Author  Daniel Zorychta

Brief   Output the first part of files.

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
#include <dnx/misc.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define BUFFER_SIZE   1024
#define DEFAULT_LINES 10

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
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(head, STACK_DEPTH_LOW);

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
        printf("Usage: %s [-n LINES | -c BYTES | -LINES] [FILE]...\n", name);
        printf("Print the first 10 lines of each FILE ('-' or no FILE: stdin).\n");
        printf("  -n N  first N lines\n");
        printf("  -c N  first N bytes\n");
}

//==============================================================================
/**
 * @brief  Parse count.
 *
 * @param  str          number
 * @param  val          result
 *
 * @return true on success.
 */
//==============================================================================
static bool parse_count(const char *str, u64_t *val)
{
        if ((str == NULL) or not isdigit((unsigned char)*str)) {
                return false;
        }

        u64_t v = 0;
        for (; isdigit((unsigned char)*str); str++) {
                v = v * 10 + (*str - '0');
        }

        *val = v;
        return (*str == '\0');
}

//==============================================================================
/**
 * @brief  Print the first part of file.
 *
 * @param  path         file path ('-': stdin)
 * @param  count        number of lines or bytes
 * @param  bytes        count is number of bytes
 *
 * @return true on success.
 */
//==============================================================================
static bool head(const char *path, u64_t count, bool bytes)
{
        bool std = isstreq(path, "-");
        FILE *f = std ? stdin : fopen(path, "r");
        if (f == NULL) {
                fprintf(stderr, "head: %s: %s\n", path, strerror(errno));
                return false;
        }

        while (count > 0) {
                size_t chunk = bytes ? (size_t)min((u64_t)sizeof(global->buf), count) : sizeof(global->buf);
                size_t n = fread(global->buf, 1, chunk, f);
                if (n == 0) {
                        break;
                }

                // lines: data up to the last requested new line character
                size_t out = n;
                if (not bytes) {
                        for (size_t i = 0; i < n; i++) {
                                if ((global->buf[i] == '\n') and (--count == 0)) {
                                        out = i + 1;
                                        break;
                                }
                        }
                } else {
                        count -= n;
                }

                fwrite(global->buf, 1, out, stdout);

                // lines: requested bytes are counted as lines are found
                if (not bytes and (out < n)) {
                        break;
                }
        }

        bool ok = not ferror(f);
        if (not ok) {
                fprintf(stderr, "head: %s: %s\n", path, strerror(errno));
        }

        if (not std) {
                fclose(f);
        }

        return ok;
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
        u64_t count = DEFAULT_LINES;
        bool bytes = false;
        int first = 1;

        for (; (first < argc) and (argv[first][0] == '-') and argv[first][1]; first++) {
                const char *arg = argv[first];

                if (isstreq(arg, "--")) {
                        first++;
                        break;
                } else if (isstreq(arg, "-h") or isstreq(arg, "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else if ((arg[1] == 'n') or (arg[1] == 'c')) {
                        bytes = (arg[1] == 'c');
                        const char *val = arg[2] ? &arg[2] : ((first + 1 < argc) ? argv[++first] : NULL);
                        if (not parse_count(val, &count)) {
                                fprintf(stderr, "head: invalid number '%s'\n", val ? val : "");
                                return EXIT_FAILURE;
                        }
                } else if (parse_count(&arg[1], &count)) {
                        bytes = false;
                } else {
                        fprintf(stderr, "head: invalid option '%s'\n", arg);
                        print_help(argv[0]);
                        return EXIT_FAILURE;
                }
        }

        bool ok = true;
        int nfiles = argc - first;

        if (nfiles == 0) {
                ok = head("-", count, bytes);
        }

        for (int i = first; i < argc; i++) {
                if (nfiles > 1) {
                        printf("%s==> %s <==\n", (i > first) ? "\n" : "", argv[i]);
                }
                ok = head(argv[i], count, bytes) and ok;
        }

        return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

/*==============================================================================
  End of file
==============================================================================*/
