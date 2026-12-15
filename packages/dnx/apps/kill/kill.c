/*==============================================================================
File    kill.c

Author  Daniel Zorychta

Brief   Terminate processes.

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

        Signals are emulated: TERM asks the process to finish
        (process_terminate(), the program checks the request), KILL stops the
        process at once (process_kill()).

==============================================================================*/

/*==============================================================================
  Include files
==============================================================================*/
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#include <dnx/misc.h>
#include <dnx/thread.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define SIG_TERM 15
#define SIG_KILL 9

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
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(kill, STACK_DEPTH_LOW);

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
        printf("Usage: %s [-s SIGNAL | -SIGNAL] PID...\n", name);
        printf("       %s -l\n", name);
        printf("Signals: TERM (15, default) asks the process to finish,\n");
        printf("         KILL (9) stops the process immediately.\n");
}

//==============================================================================
/**
 * @brief  Signal number of name or number.
 *
 * @param  sig          signal name (TERM, SIGTERM, KILL, SIGKILL) or number
 *
 * @return Signal number or -1 if not supported.
 */
//==============================================================================
static int signal_number(const char *sig)
{
        if (strncasecmp(sig, "SIG", 3) == 0) {
                sig += 3;
        }

        if ((strcasecmp(sig, "TERM") == 0) or isstreq(sig, "15")) {
                return SIG_TERM;
        } else if ((strcasecmp(sig, "KILL") == 0) or isstreq(sig, "9")) {
                return SIG_KILL;
        }

        return -1;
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
        int sig = SIG_TERM;
        int first = 1;

        if ((argc > 1) and (isstreq(argv[1], "-h") or isstreq(argv[1], "--help"))) {
                print_help(argv[0]);
                return EXIT_SUCCESS;
        }

        if ((argc > 1) and isstreq(argv[1], "-l")) {
                printf("%2d) SIGKILL\n%2d) SIGTERM\n", SIG_KILL, SIG_TERM);
                return EXIT_SUCCESS;
        }

        if ((argc > 2) and isstreq(argv[1], "-s")) {
                sig = signal_number(argv[2]);
                first = 3;
                if (sig < 0) {
                        fprintf(stderr, "kill: %s: invalid signal\n", argv[2]);
                        return EXIT_FAILURE;
                }

        } else if ((argc > 1) and (argv[1][0] == '-') and argv[1][1] and not isstreq(argv[1], "--")) {
                sig = signal_number(argv[1] + 1);
                first = 2;
                if (sig < 0) {
                        fprintf(stderr, "kill: %s: invalid signal\n", argv[1] + 1);
                        return EXIT_FAILURE;
                }

        } else if ((argc > 1) and isstreq(argv[1], "--")) {
                first = 2;
        }

        if (first >= argc) {
                print_help(argv[0]);
                return EXIT_FAILURE;
        }

        bool ok = true;

        for (int i = first; i < argc; i++) {
                char *end = NULL;
                long pid = strtol(argv[i], &end, 10);

                if ((end == argv[i]) or (*end != '\0') or (pid <= 0)) {
                        fprintf(stderr, "kill: %s: arguments must be process IDs\n", argv[i]);
                        ok = false;
                        continue;
                }

                int err = (sig == SIG_KILL) ? process_kill((pid_t)pid) : process_terminate((pid_t)pid);
                if (err != 0) {
                        fprintf(stderr, "kill: (%ld): %s\n", pid, strerror(errno));
                        ok = false;
                }
        }

        return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

/*==============================================================================
  End of file
==============================================================================*/
