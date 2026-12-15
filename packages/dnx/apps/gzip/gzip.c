/*==============================================================================
File    gzip.c

Author  Daniel Zorychta

Brief   gzip.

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
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#include <dnx/misc.h>
#include <zlib/zlib.h>

/*==============================================================================
  Local macros
==============================================================================*/

/*==============================================================================
  Local object types
==============================================================================*/

/*==============================================================================
  Local function prototypes
==============================================================================*/
/*==============================================================================
  Local objects
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        u8_t buf[4096];
};

/*==============================================================================
  Exported objects
==============================================================================*/
PROGRAM_PARAMS(gzip, STACK_DEPTH_MEDIUM);

/*==============================================================================
  External objects
==============================================================================*/

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * Main program function.
 *
 * @param argc      argument count
 * @param argv      arguments
 *
 * @return 0 on success, EXIT_FAILURE on error.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        if (argc < 4) {
                printf("Usage: %s [arg] <in-file> <out-file>\n", argv[0]);
                printf("  -c    compress\n");
                printf("  -d    decompress\n");
                return EXIT_FAILURE;
        }

        if (isstreq(argv[1], "-c")) {
                FILE *fp = fopen(argv[2], "r");

                if (fp == NULL) {
                        printf("gzip: %s: %s\n", argv[2], strerror(errno));
                        return EXIT_FAILURE;
                }

                gzFile gz = gzopen(argv[3], "w");

                if (gz == NULL) {
                        printf("gzip: %s: %s\n", argv[3], strerror(errno));
                        fclose(fp);
                        return EXIT_FAILURE;
                }

                int result = EXIT_SUCCESS;

                while (true) {
                        int n = fread(global->buf, 1, sizeof(global->buf), fp);

                        if (n > 0) {
                                if (gzwrite(gz, global->buf, n) != n) {
                                        printf("gzip: %s\n", gzerror(gz, NULL));
                                        result = EXIT_FAILURE;
                                        break;
                                }
                        } else {
                                break;
                        }
                }

                if ((result == EXIT_SUCCESS) and ferror(fp)) {
                        printf("gzip: %s: read error.\n", argv[2]);
                        result = EXIT_FAILURE;
                }

                fclose(fp);

                if (gzclose(gz) != Z_OK) {
                        printf("gzip: %s: write error.\n", argv[3]);
                        result = EXIT_FAILURE;
                }

                return result;

        } else if (isstreq(argv[1], "-d")) {
                gzFile gz = gzopen(argv[2], "r");

                if (gz == NULL) {
                        printf("gzip: %s: %s\n", argv[2], strerror(errno));
                        return EXIT_FAILURE;
                }

                FILE *fp = fopen(argv[3], "w");

                if (fp == NULL) {
                        printf("gzip: %s: %s\n", argv[3], strerror(errno));
                        gzclose(gz);
                        return EXIT_FAILURE;
                }

                int result = EXIT_SUCCESS;

                while (true) {
                        int n = gzread(gz, global->buf, sizeof(global->buf));

                        if (n < 0) {
                                printf("gzip: %s\n", gzerror(gz, NULL));
                                result = EXIT_FAILURE;
                                break;
                        } else if (n == 0) {
                                break;
                        }

                        if (fwrite(global->buf, 1, n, fp) != cast(size_t, n)) {
                                printf("gzip: %s: write error.\n", argv[3]);
                                result = EXIT_FAILURE;
                                break;
                        }
                }

                if (result == EXIT_SUCCESS) {
                        int zerr = Z_OK;

                        gzerror(gz, &zerr);

                        if (zerr != Z_OK) {
                                printf("gzip: %s\n", gzerror(gz, NULL));
                                result = EXIT_FAILURE;
                        }
                }

                if (fclose(fp) != 0) {
                        printf("gzip: %s: write error.\n", argv[3]);
                        result = EXIT_FAILURE;
                }

                gzclose(gz);

                return result;

        } else {
                printf("Unknown argument '%s'\n", argv[1]);
                return EXIT_FAILURE;
        }
}

/*==============================================================================
  End of file
==============================================================================*/
