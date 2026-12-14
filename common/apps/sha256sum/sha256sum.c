/*==============================================================================
File    sha256sum.c

Author  Daniel Zorychta

Brief   Print or check SHA-256 checksums.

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
#include <dnx/misc.h>
#include <sha256.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define BUFFER_SIZE 8192
#define LINE_LEN    512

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
        SHA256_CTX ctx;
        u8_t hash[SHA256_BLOCK_SIZE];
        char hex[2 * SHA256_BLOCK_SIZE + 1];
        u8_t *buf;
        bool quiet;
        bool status;
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(sha256sum, STACK_DEPTH_LOW);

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
        printf("Usage: %s [FILE]...\n", name);
        printf("       %s -c [--quiet] [--status] [FILE]...\n", name);
        printf("Print or check SHA-256 checksums ('-' or no FILE: stdin).\n");
        printf("  -c        read checksums from FILE and check them\n");
        printf("  --quiet   do not print OK of checked files\n");
        printf("  --status  print nothing, exit status shows result\n");
}

//==============================================================================
/**
 * @brief  Allocate I/O buffer aligned to data cache line (DMA transfers
 *         without bounce buffers).
 *
 * @param  size         buffer size
 *
 * @return Pointer to buffer (released by free()) or NULL on error.
 */
//==============================================================================
static void *io_buffer_alloc(size_t size)
{
        long line = sysconf(_SC_LEVEL1_DCACHE_LINESIZE);
        size_t align = (line > (long)sizeof(void *)) ? (size_t)line : sizeof(void *);

        void *buf = NULL;
        return (posix_memalign(&buf, align, size) == 0) ? buf : NULL;
}

//==============================================================================
/**
 * @brief  Calculate hash of file as hexadecimal string (global->hex).
 *
 * @param  path         file path ('-': stdin)
 *
 * @return true on success, false on error (errno is set).
 */
//==============================================================================
static bool calculate_hash(const char *path)
{
        bool std = isstreq(path, "-");
        FILE *f = std ? stdin : fopen(path, "r");
        if (f == NULL) {
                return false;
        }

        sha256_init(&global->ctx);

        size_t n;
        while ((n = fread(global->buf, 1, BUFFER_SIZE, f)) > 0) {
                sha256_update(&global->ctx, global->buf, n);
        }

        bool ok = not ferror(f);
        int err = errno;

        if (not std) {
                fclose(f);
        }

        if (not ok) {
                errno = err ? err : EIO;
                return false;
        }

        sha256_final(&global->ctx, global->hash);

        for (size_t i = 0; i < SHA256_BLOCK_SIZE; i++) {
                snprintf(&global->hex[2 * i], 3, "%02x", global->hash[i]);
        }

        return true;
}

//==============================================================================
/**
 * @brief  Check hashes listed in file (lines "<hash>  <file>" or
 *         "<hash> *<file>").
 *
 * @param  path         list path ('-': stdin)
 *
 * @return Number of errors (not matching, not readable files, bad lines).
 */
//==============================================================================
static int check_list(const char *path)
{
        bool std = isstreq(path, "-");
        FILE *f = std ? stdin : fopen(path, "r");
        if (f == NULL) {
                fprintf(stderr, "sha256sum: %s: %s\n", path, strerror(errno));
                return 1;
        }

        char *line = malloc(LINE_LEN);
        if (line == NULL) {
                fprintf(stderr, "sha256sum: %s\n", strerror(ENOMEM));
                if (not std) {
                        fclose(f);
                }
                return 1;
        }

        int errors = 0;
        int checked = 0;

        while (fgets(line, LINE_LEN, f)) {
                size_t len = strlen(line);
                while ((len > 0) and ((line[len - 1] == '\n') or (line[len - 1] == '\r'))) {
                        line[--len] = '\0';
                }

                if ((len == 0) or (line[0] == '#')) {
                        continue;
                }

                bool valid = (len > 2 * SHA256_BLOCK_SIZE + 2) and (line[2 * SHA256_BLOCK_SIZE] == ' ') and
                        ((line[2 * SHA256_BLOCK_SIZE + 1] == ' ') or
                                (line[2 * SHA256_BLOCK_SIZE + 1] == '*'));

                for (size_t i = 0; valid and (i < 2 * SHA256_BLOCK_SIZE); i++) {
                        valid = (strchr("0123456789abcdefABCDEF", line[i]) != NULL);
                }

                if (not valid) {
                        if (not global->status) {
                                fprintf(stderr, "sha256sum: %s: improperly formatted line\n", path);
                        }
                        errors++;
                        continue;
                }

                const char *file = &line[2 * SHA256_BLOCK_SIZE + 2];
                checked++;

                if (not calculate_hash(file)) {
                        if (not global->status) {
                                printf("%s: FAILED open or read (%s)\n", file, strerror(errno));
                        }
                        errors++;

                } else if (strncasecmp(global->hex, line, 2 * SHA256_BLOCK_SIZE) != 0) {
                        if (not global->status) {
                                printf("%s: FAILED\n", file);
                        }
                        errors++;

                } else if (not global->quiet and not global->status) {
                        printf("%s: OK\n", file);
                }
        }

        if ((checked == 0) and not global->status) {
                fprintf(stderr, "sha256sum: %s: no properly formatted checksum lines found\n", path);
                errors++;
        }

        free(line);

        if (not std) {
                fclose(f);
        }

        return errors;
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
        bool check = false;
        int first = 1;

        for (; (first < argc) and (argv[first][0] == '-') and argv[first][1]; first++) {
                const char *arg = argv[first];

                if (isstreq(arg, "--")) {
                        first++;
                        break;
                } else if (isstreq(arg, "-c") or isstreq(arg, "--check")) {
                        check = true;
                } else if (isstreq(arg, "--quiet")) {
                        global->quiet = true;
                } else if (isstreq(arg, "--status")) {
                        global->status = true;
                } else if (isstreq(arg, "-h") or isstreq(arg, "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else {
                        fprintf(stderr, "sha256sum: invalid option '%s'\n", arg);
                        print_help(argv[0]);
                        return EXIT_FAILURE;
                }
        }

        global->buf = io_buffer_alloc(BUFFER_SIZE);
        if (global->buf == NULL) {
                fprintf(stderr, "sha256sum: %s\n", strerror(ENOMEM));
                return EXIT_FAILURE;
        }

        int errors = 0;
        int count = argc - first;
        const char *std_arg[] = {"-"};
        const char *const *files = (count > 0) ? (const char *const *)&argv[first] : std_arg;
        count = max(count, 1);

        for (int i = 0; i < count; i++) {
                if (check) {
                        errors += check_list(files[i]);

                } else if (calculate_hash(files[i])) {
                        printf("%s  %s\n", global->hex, files[i]);

                } else {
                        fprintf(stderr, "sha256sum: %s: %s\n", files[i], strerror(errno));
                        errors++;
                }
        }

        free(global->buf);

        return errors ? EXIT_FAILURE : EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
