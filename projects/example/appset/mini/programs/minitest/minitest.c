/*==============================================================================
@file   minitest.c

@author Daniel Zorychta

@brief  Test of the single application mode (kernel __OS_APPSET_MODE__ 2) in the
        POSIX simulator (make test-sim-mini). The program is the only program
        of the appset and is started by the kernel. Results are printed to UART
        0 (simulator terminal), the program finishes by exit(), which restarts
        the system (the test checks that the program is started again).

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
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <time.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <dnx/misc.h>
#include <dnx/os.h>
#include <dnx/thread.h>

/*==============================================================================
  Local macros
==============================================================================*/
#define THREADS    2
#define INCREMENTS 50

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
        mutex_t *mtx;
        int counter;
        int failed;
};

/*==============================================================================
  Exported objects
==============================================================================*/

/*==============================================================================
  External objects
==============================================================================*/

/*==============================================================================
  Function definitions
==============================================================================*/
PROGRAM_PARAMS(minitest, STACK_DEPTH_MEDIUM);

//==============================================================================
/**
 * @brief  Print result of check.
 *
 * @param  name         name of check
 * @param  ok           result
 */
//==============================================================================
static void check(const char *name, bool ok)
{
        printf("MINITEST: %s: %s\n", name, ok ? "ok" : "FAILED");

        if (not ok) {
                global->failed++;
        }
}

//==============================================================================
/**
 * @brief  Thread incrementing the counter under mutex.
 *
 * @param  arg          not used
 *
 * @return 0
 */
//==============================================================================
static int worker(void *arg)
{
        UNUSED_ARG1(arg);

        for (int i = 0; i < INCREMENTS; i++) {
                mutex_lock(global->mtx, MAX_DELAY_MS);
                int value = global->counter;
                msleep(1);
                global->counter = value + 1;
                mutex_unlock(global->mtx);
        }

        return 0;
}

//==============================================================================
/**
 * @brief  Main function.
 *
 * @param  argc         count of arguments
 * @param  argv         arguments
 *
 * @return Exit status (exit() restarts system before).
 */
//==============================================================================
int main(int argc, char *argv[])
{
        mount("ramfs", "", "/", "");
        mkdir("/tmp", 0777);

        // UART 0 opened directly by the driver (no TTY, no device node)
        driver_init("UART", 0, 0, NULL, NULL);
        FILE *uart = fopen("dev://UART:0:0", "r+");
        if (uart) {
                stdout = uart;
                stderr = uart;
        }

        printf("MINITEST: start\n");

        check("stdio dev://UART:0:0", uart != NULL);
        check("arguments", (argc == 1) and (strcmp(argv[0], "minitest") == 0));

        // file system
        FILE *f = fopen("/tmp/test.txt", "w");
        if (f) {
                fprintf(f, "value %d %s\n", 1234, "dnx");
                fclose(f);
        }

        int value = 0;
        char word[8] = "";
        f = fopen("/tmp/test.txt", "r");
        if (f) {
                if (fscanf(f, "value %d %7s", &value, word) != 2) {
                        value = 0;
                }
                fclose(f);
        }
        check("ramfs file", (value == 1234) and (strcmp(word, "dnx") == 0));

        // formatter and scanner of libc (shared with kernel)
        char buf[32];
        snprintf(buf, sizeof(buf), "%5.2f|%-4s|%x", 3.14159, "ab", 255u);
        unsigned hex = 0;
        float x = 0;
        int n = sscanf("ff 2.5", "%x %f", &hex, &x);
        check("printf", strcmp(buf, " 3.14|ab  |ff") == 0);
        check("scanf", (n == 2) and (hex == 255) and (x > 2.4f) and (x < 2.6f));

        // time string (buffer in the context of the process)
        time_t t = 0;
        const char *ts = ctime(&t);
        check("ctime", (ts != NULL) and (strstr(ts, "1970") != NULL));

        // threads, mutex and global variables
        global->mtx = mutex_new(MUTEX_TYPE_NORMAL);
        thread_attr_t attr = {.stack_depth = STACK_DEPTH_LOW, .priority = PRIORITY_NORMAL, .detached = false};
        tid_t tid[THREADS];
        for (int i = 0; i < THREADS; i++) {
                tid[i] = thread_create(worker, &attr, NULL);
        }

        for (int i = 0; i < THREADS; i++) {
                if (tid[i]) {
                        thread_join(tid[i], NULL);
                }
        }
        check("threads and mutex", (global->mtx != NULL) and (global->counter == THREADS * INCREMENTS));

        // the application is the only program
        errno = 0;
        int r = system("ls");
        check("system() fails", (r == -1) and (errno == ENOENT));

        printf("MINITEST: %s\n", global->failed ? "FAILED" : "PASS");
        fflush(stdout);

        // exit of the application restarts system
        exit(EXIT_SUCCESS);
        return EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
