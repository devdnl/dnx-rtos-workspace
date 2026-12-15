/*==============================================================================
@file   initctl.c

@author Daniel Zorychta

@brief  Control of the service manager (initsys).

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
#include <unistd.h>
#include <dnx/misc.h>
#include <dnx/thread.h>
#include <dnx/initsys.h>

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        char request[80];
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(initctl, STACK_DEPTH_MEDIUM);

/*==============================================================================
  Function definitions
==============================================================================*/
//==============================================================================
/**
 * @brief Function prints help.
 */
//==============================================================================
static void print_help(const char *name)
{
        printf("Usage: %s <command> [unit]\n", name);
        puts("  status [unit]    state of units");
        puts("  start <unit>     start unit and units required by it");
        puts("  stop <unit>      stop unit and units that require it");
        puts("  restart <unit>   restart unit");
        puts("  check [dir]      check unit files without starting");
        puts("  reboot           stop system and restart");
        puts("  poweroff         stop system and shut down");
}

//==============================================================================
/**
 * @brief Main function
 */
//==============================================================================
int main(int argc, char *argv[])
{
        if (argc < 2 || isstreq(argv[1], "-h") || isstreq(argv[1], "--help")) {
                print_help(argv[0]);
                return EXIT_FAILURE;
        }

        // unit files are checked without the running manager
        if (isstreq(argv[1], "check")) {
                if (argc > 2) {
                        snprintf(global->request, sizeof(global->request), "initsys --check -d %s", argv[2]);
                } else {
                        snprintf(global->request, sizeof(global->request), "initsys --check");
                }

                return system(global->request) == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
        }

        snprintf(global->request, sizeof(global->request), "%s %s", argv[1], (argc > 2) ? argv[2] : "");

        int result = initsys_request(global->request, stdout);
        if (result == INITSYS_NO_MANAGER) {
                fprintf(stderr, "%s: service manager is not running\n", argv[0]);
        }

        return (result == INITSYS_OK) ? EXIT_SUCCESS : EXIT_FAILURE;
}

/*==============================================================================
  End of file
==============================================================================*/
