/*==============================================================================
File    irqstat.c

Author  Daniel Zorychta

Brief   Interrupt statistics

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
#include <ctype.h>
#include <fcntl.h>
#include <unistd.h>
#include <iso646.h>
#include <errno.h>
#include <dnx/os.h>

/*==============================================================================
  Local macros
==============================================================================*/
#define IRQ_FILE  "/proc/interrupts"
#define IRQ_NUM   256
#define READ_SIZE 512
#define LINE_SIZE 96
#define MAX_CORES 2

/*==============================================================================
  Local objects
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        uint32_t *count[MAX_CORES]; // previous values, index: interrupt number + 1 (-1: SysTick)
        char buf[READ_SIZE];
        char line[LINE_SIZE];
        uint32_t total[MAX_CORES];
        uint32_t total_rate[MAX_CORES];
        int cores; // number of columns in the file
};

/*==============================================================================
  Exported objects
==============================================================================*/
PROGRAM_PARAMS(irqstat, STACK_SIZE_1K);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  Function handles line of the file "<number>: <count> <name>". Each CPU
 *         core has own column with counters.
 *
 * @param  line         line
 * @param  period_ms    time since the previous read, 0: only store counters
 *
 * @return On success true is returned, false when there is no free memory.
 */
//==============================================================================
static bool handle_line(char *line, uint32_t period_ms)
{
        line += strspn(line, " ");

        char *end = line;
        long num = strtol(line, &end, 10);
        if ((end == line) or (*end != ':') or (num < -1) or (num >= IRQ_NUM - 1)) {
                return true;
        }

        uint32_t count[MAX_CORES];
        uint32_t rate[MAX_CORES];
        int cores = 0;

        end++;
        while ((cores < MAX_CORES) and isdigit((unsigned char)end[strspn(end, " ")])) {
                if (global->count[cores] == NULL) {
                        global->count[cores] = calloc(IRQ_NUM, sizeof(uint32_t));
                        if (global->count[cores] == NULL) {
                                return false;
                        }
                }

                count[cores] = strtoul(end, &end, 10);
                rate[cores] = count[cores] - global->count[cores][num + 1];
                global->count[cores][num + 1] = count[cores];
                cores++;
        }

        global->cores = cores;

        if (period_ms > 0) {
                printf("%3ld  %-28s", num, end + strspn(end, " "));

                for (int i = 0; i < cores; i++) {
                        rate[i] = (((uint64_t)rate[i] * 1000) + (period_ms / 2)) / period_ms;
                        global->total[i] += count[i];
                        global->total_rate[i] += rate[i];
                        printf(" %10lu %8lu", (unsigned long)count[i], (unsigned long)rate[i]);
                }

                puts("");
        }

        return true;
}

//==============================================================================
/**
 * @brief  Function reads counters of interrupts.
 *
 * @param  period_ms    time since the previous read, 0: only store counters
 *
 * @return On success true is returned.
 */
//==============================================================================
static bool read_counters(uint32_t period_ms)
{
        int fd = open(IRQ_FILE, O_RDONLY);
        if (fd == -1) {
                if (errno == ENOENT) {
                        fputs("irqstat: no " IRQ_FILE " (statistics disabled in the kernel configuration"
                              " or procfs not mounted)\n",
                                stderr);
                } else {
                        perror(IRQ_FILE);
                }
                return false;
        }

        size_t len = 0;
        ssize_t n;
        while ((n = read(fd, global->buf, sizeof(global->buf))) > 0) {
                for (ssize_t i = 0; i < n; i++) {
                        if (global->buf[i] == '\n') {
                                global->line[len] = '\0';
                                if (not handle_line(global->line, period_ms)) {
                                        close(fd);
                                        perror("irqstat");
                                        return false;
                                }
                                len = 0;

                        } else if (len < sizeof(global->line) - 1) {
                                global->line[len++] = global->buf[i];
                        }
                }
        }

        close(fd);

        if (n < 0) {
                perror(IRQ_FILE);
                return false;
        }

        return true;
}

//==============================================================================
/**
 * @brief  Main program function.
 *
 * @param  argc      argument count
 * @param  argv      arguments
 */
//==============================================================================
int main(int argc, char *argv[])
{
        int interval = (argc > 1) ? atoi(argv[1]) : 1;
        int reports = (argc > 2) ? atoi(argv[2]) : 1;

        if ((argc > 3) or (interval < 1) or (interval > 3600) or (reports < 0)) {
                printf("Usage: %s [interval [count]]\n", argv[0]);
                puts("  interval  measurement time in seconds, default 1");
                puts("  count     number of reports, default 1, 0: endless (CTRL+C)");
                return EXIT_FAILURE;
        }

        uint32_t time_ref = get_uptime_ms();
        if (not read_counters(0)) {
                return EXIT_FAILURE;
        }

        for (int i = 0; (reports == 0) or (i < reports); i++) {
                sleep(interval);

                uint32_t now = get_uptime_ms();
                uint32_t period_ms = now - time_ref;
                time_ref = now;

                memset(global->total, 0, sizeof(global->total));
                memset(global->total_rate, 0, sizeof(global->total_rate));

                printf("%sIRQ  %-28s", (i > 0) ? "\n" : "", "NAME");
                for (int core = 0; core < global->cores; core++) {
                        if (global->cores > 1) {
                                printf("       CPU%d %8s", core, "/s");
                        } else {
                                printf(" %10s %8s", "TOTAL", "/s");
                        }
                }
                puts("");

                if (not read_counters((period_ms > 0) ? period_ms : 1)) {
                        return EXIT_FAILURE;
                }

                printf("     %-28s", "all");
                for (int core = 0; core < global->cores; core++) {
                        printf(" %10lu %8lu", (unsigned long)global->total[core],
                                (unsigned long)global->total_rate[core]);
                }
                puts("");
        }

        return EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
