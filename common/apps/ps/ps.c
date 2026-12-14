/*==============================================================================
File    ps.c

Author  Daniel Zorychta

Brief   Report processes.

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
#include <dnx/misc.h>
#include <dnx/thread.h>
#include <auth.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define CMDLINE_LEN 256
#define USER_LEN    8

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
        process_stat_t stat;
        auth_user_t user;
        char cmdline[CMDLINE_LEN];
        char name[USER_LEN + 1];
        uid_t name_uid;
        bool name_valid;
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(ps, STACK_DEPTH_LOW);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  User name of user ID (number when the user has no account).
 *
 * @param  uid          user ID
 *
 * @return User name.
 */
//==============================================================================
static const char *user_name(uid_t uid)
{
        if (global->name_valid and (global->name_uid == uid)) {
                return global->name;
        }

        if (auth_get_user(NULL, uid, &global->user) == 0) {
                strlcpy(global->name, global->user.name, sizeof(global->name));
        } else if (uid == 0) {
                strlcpy(global->name, "root", sizeof(global->name));
        } else {
                snprintf(global->name, sizeof(global->name), "%u", uid);
        }

        global->name_uid = uid;
        global->name_valid = true;

        return global->name;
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
        if (argc > 1) {
                printf("Usage: %s\n", argv[0]);
                printf("Columns: process ID, user, priority, threads, memory, CPU load, command.\n");
                return (isstreq(argv[1], "-h") or isstreq(argv[1], "--help")) ? EXIT_SUCCESS : EXIT_FAILURE;
        }

        printf("  PID USER      PR  TH      MEM  %%CPU CMD\n");

        global->stat.cmdline_buf = global->cmdline;
        global->stat.cmdline_len = sizeof(global->cmdline);

        for (size_t seek = 0; process_stat_seek(seek, &global->stat) == 0; seek++) {
                process_stat_t *s = &global->stat;

                // command line without trailing spaces
                size_t len = strnlen(global->cmdline, sizeof(global->cmdline) - 1);
                while ((len > 0) and (global->cmdline[len - 1] == ' ')) {
                        len--;
                }
                global->cmdline[len] = '\0';

                printf("%5u %-8s %3d %3u %8u %3u.%u %s\n", (unsigned)s->pid, user_name(s->uid), s->priority,
                        s->threads_count, (unsigned)s->memory_usage, s->CPU_load / 10, s->CPU_load % 10,
                        global->cmdline);
        }

        return EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
