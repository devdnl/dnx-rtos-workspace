/*==============================================================================
File    wc.c

Author  Daniel Zorychta

Brief   Print line, word and byte counts of files.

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
#define BUFFER_SIZE 2048

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
typedef struct {
        u64_t lines;
        u64_t words;
        u64_t bytes;
} counts_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        u8_t buf[BUFFER_SIZE];
        bool show_lines;
        bool show_words;
        bool show_bytes;
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(wc, STACK_DEPTH_LOW);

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
        printf("Usage: %s [-lwc] [FILE]...\n", name);
        printf("Print new line, word and byte counts ('-' or no FILE: stdin).\n");
        printf("  -l  lines\n");
        printf("  -w  words\n");
        printf("  -c  bytes\n");
}

//==============================================================================
/**
 * @brief  Count lines, words and bytes of file.
 *
 * @param  path         file path ('-': stdin)
 * @param  c            counts
 *
 * @return true on success.
 */
//==============================================================================
static bool count(const char *path, counts_t *c)
{
        bool std = isstreq(path, "-");
        FILE *f = std ? stdin : fopen(path, "r");
        if (f == NULL) {
                fprintf(stderr, "wc: %s: %s\n", path, strerror(errno));
                return false;
        }

        memset(c, 0, sizeof(*c));
        bool in_word = false;
        size_t n;

        while ((n = fread(global->buf, 1, sizeof(global->buf), f)) > 0) {
                c->bytes += n;

                for (size_t i = 0; i < n; i++) {
                        u8_t ch = global->buf[i];

                        if (ch == '\n') {
                                c->lines++;
                        }

                        if (isspace(ch)) {
                                in_word = false;
                        } else if (not in_word) {
                                in_word = true;
                                c->words++;
                        }
                }
        }

        bool ok = not ferror(f);
        if (not ok) {
                fprintf(stderr, "wc: %s: %s\n", path, strerror(errno));
        }

        if (not std) {
                fclose(f);
        }

        return ok;
}

//==============================================================================
/**
 * @brief  Print counts.
 *
 * @param  c            counts
 * @param  name         file name (NULL: not printed)
 */
//==============================================================================
static void print_counts(const counts_t *c, const char *name)
{
        const u64_t val[] = {c->lines, c->words, c->bytes};
        const bool show[] = {global->show_lines, global->show_words, global->show_bytes};
        int fields = show[0] + show[1] + show[2];
        bool sep = false;

        for (int i = 0; i < 3; i++) {
                if (show[i]) {
                        // single count of stdin is printed without padding
                        printf((name or (fields > 1)) ? "%s%7llu" : "%s%llu", sep ? " " : "",
                                (unsigned long long)val[i]);
                        sep = true;
                }
        }

        printf(name ? " %s\n" : "\n", name);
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
        int first = 1;

        for (; (first < argc) and (argv[first][0] == '-') and argv[first][1]; first++) {
                if (isstreq(argv[first], "--")) {
                        first++;
                        break;
                }

                if (isstreq(argv[first], "-h") or isstreq(argv[first], "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                }

                for (const char *o = &argv[first][1]; *o; o++) {
                        switch (*o) {
                        case 'l':
                                global->show_lines = true;
                                break;
                        case 'w':
                                global->show_words = true;
                                break;
                        case 'c':
                                global->show_bytes = true;
                                break;
                        default:
                                fprintf(stderr, "wc: invalid option -- '%c'\n", *o);
                                print_help(argv[0]);
                                return EXIT_FAILURE;
                        }
                }
        }

        if (not(global->show_lines or global->show_words or global->show_bytes)) {
                global->show_lines = global->show_words = global->show_bytes = true;
        }

        bool ok = true;
        counts_t c;
        counts_t total = {0, 0, 0};
        int nfiles = argc - first;

        if (nfiles == 0) {
                if (count("-", &c)) {
                        print_counts(&c, NULL);
                } else {
                        ok = false;
                }
        }

        for (int i = first; i < argc; i++) {
                if (count(argv[i], &c)) {
                        print_counts(&c, argv[i]);
                        total.lines += c.lines;
                        total.words += c.words;
                        total.bytes += c.bytes;
                } else {
                        ok = false;
                }
        }

        if (nfiles > 1) {
                print_counts(&total, "total");
        }

        return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

/*==============================================================================
  End of file
==============================================================================*/
