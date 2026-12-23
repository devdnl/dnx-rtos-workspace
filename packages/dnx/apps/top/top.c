/*==============================================================================
@file   top.c

@author Daniel Zorychta

@brief  Application show CPU load

        MIT License

        Copyright (C) 2025 Daniel Zorychta <daniel.zorychta@gmail.com>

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
#include <errno.h>
#include <string.h>
#include <time.h>
#include <sys/ioctl.h>
#include <dnx/os.h>
#include <dnx/thread.h>
#include <dnx/vt100.h>
#include <dnx/misc.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define KEY_READ_INTERVAL_SEC (CLOCKS_PER_SEC / 100)
#define REFRESH_INTERVAL_SEC  (CLOCKS_PER_SEC * 1)
#define MSG_LINE_POS          VT100_CURSOR_HOME VT100_CURSOR_DOWN(5) VT100_ERASE_LINE_FROM_CUR
#define ERASE_DOWN            "\033[J"
#define HEADER_LINES          7  // summary, empty line, header of table
#define DEFAULT_COLS          80 // terminal does not report its size
#define DEFAULT_ROWS          24
#define MIN_COLS              50
#define ELLIPSIS              "\u2026"
#define KEY_UP                0x101
#define KEY_DOWN              0x102
#define KEY_PAGE_UP           0x103
#define KEY_PAGE_DOWN         0x104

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
        memstat_t mem;
        char cmdline[512];
        process_stat_t pstat;
        bool show_threads;
        uint refresh_inteval_s;
        int iterations;  // 0: until q
        int opt_cols;    // 0: size of terminal
        int opt_rows;
        int cols;
        int rows;
        int first;       // first shown process (scroll)
        int page;        // number of shown processes (scroll step of page)
        bool full_cmd;   // whole command lines (wrapped)
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(top, STACK_SIZE_1K);

/*==============================================================================
  Function definitions
==============================================================================*/
//==============================================================================
/**
 * @brief Function reads size of terminal (window size reported by terminal,
 *        options -w and -r have priority).
 */
//==============================================================================
static void get_terminal_size(void)
{
        TTY_window_size_t ws;
        if (ioctl(fileno(stdout), IOCTL_TTY__GET_WINDOW_SIZE, &ws) == 0) {
                global->cols = ws.cols;
                global->rows = ws.rows;
        } else {
                global->cols = DEFAULT_COLS;
                global->rows = DEFAULT_ROWS;
        }

        if (global->opt_cols > 0) {
                global->cols = global->opt_cols;
        }

        if (global->opt_rows > 0) {
                global->rows = global->opt_rows;
        }

        global->cols = max(global->cols, MIN_COLS);
        global->rows = max(global->rows, HEADER_LINES + 2);
}

//==============================================================================
/**
 * @brief Function prints line of process, command is truncated to width of
 *        terminal (last column is not used: no line wrap) or wrapped in full
 *        command mode.
 *
 * @param lines         number of lines which can be printed (at least 1)
 *
 * @return Number of printed lines.
 */
//==============================================================================
static int print_process(int lines)
{
        char cpu_load_str[7];
        if (global->pstat.threads_count == 0) {
                snprintf(cpu_load_str, sizeof(cpu_load_str), "zombie");
        } else {
                snprintf(cpu_load_str, sizeof(cpu_load_str), "%3d.%d", global->pstat.CPU_load / 10,
                        global->pstat.CPU_load % 10);
        }

        const char *fmtbegin = global->show_threads ? VT100_FONT_BOLD : "";
        const char *stack_color = "";

        uint stack_max_usage_percent = (global->pstat.stack_size > 0)
                ? global->pstat.stack_max_usage * 100 / global->pstat.stack_size
                : 0;
        if (stack_max_usage_percent >= 85) {
                stack_color = VT100_FONT_COLOR_RED;
        } else if (stack_max_usage_percent >= 75) {
                stack_color = VT100_FONT_COLOR_YELLOW;
        }

        int resources = global->pstat.dir_count + global->pstat.files_count + global->pstat.mutexes_count +
                global->pstat.queue_count + global->pstat.semaphores_count + global->pstat.socket_count;

        // width of columns before command (without color sequences)
        int width = snprintf(NULL, 0, "%3d %5u %2d %7u %6u %4d %s %5u %2d %3d ", global->pstat.pid,
                (uint)global->pstat.uid, global->pstat.priority, (uint)global->pstat.memory_usage,
                (uint)global->pstat.stack_size, stack_max_usage_percent, cpu_load_str,
                global->pstat.syscalls_per_sec, global->pstat.threads_count, resources);

        int cmd_max = max(global->cols - 1 - width, 1);
        const char *cmd = global->pstat.cmdline_buf;
        int printed = 0;

        printf("%s%3d %5u %2d %7u %6u %s%4d%s %s %5u %2d %3d ", fmtbegin, global->pstat.pid,
                (uint)global->pstat.uid, global->pstat.priority, (uint)global->pstat.memory_usage,
                (uint)global->pstat.stack_size, stack_color, stack_max_usage_percent, VT100_RESET_ATTRIBUTES,
                cpu_load_str, global->pstat.syscalls_per_sec, global->pstat.threads_count, resources);

        // command: one line (truncated) or lines of full command under column CMD
        do {
                if (printed > 0) {
                        printf("%*s", width, "");
                }

                int len = strlen(cmd);
                bool last_line = not global->full_cmd or (printed + 1 >= lines);
                bool cut = last_line and (len > cmd_max);

                if (cut) {
                        len = cmd_max - 1;
                } else if (len > cmd_max) {
                        len = cmd_max;
                }

                printf("%.*s%s" VT100_RESET_ATTRIBUTES VT100_ERASE_LINE_END "\n", len, cmd, cut ? ELLIPSIS : "");
                cmd += len;
                printed++;

                if (cut or last_line) {
                        break;
                }
        } while (*cmd != '\0');

        return printed;
}

//==============================================================================
/**
 * @brief Function prints threads of process.
 *
 * @param lines         number of lines which can be printed
 *
 * @return Number of printed lines.
 */
//==============================================================================
static int print_threads(int lines)
{
        int printed = 0;

        for (int tid = 0; (tid < 32) and (printed < lines); tid++) {

                thread_stat_t stat;
                if (thread_stat(global->pstat.pid, tid, &stat) == 0) {

                        uint stack_max_usage_percent = (stat.stack_size > 0)
                                ? stat.stack_max_usage * 100 / stat.stack_size
                                : 0;
                        const char *stack_color = "";
                        if (stack_max_usage_percent >= 85) {
                                stack_color = VT100_FONT_COLOR_RED;
                        } else if (stack_max_usage_percent >= 75) {
                                stack_color = VT100_FONT_COLOR_YELLOW;
                        }

                        printf("          %2d         %6u %s%4d%s %3d.%d %5u %2d" VT100_ERASE_LINE_END "\n",
                                stat.priority, (uint)stat.stack_size, stack_color, stack_max_usage_percent,
                                VT100_RESET_ATTRIBUTES, stat.CPU_load / 10, stat.CPU_load % 10,
                                stat.syscalls_per_sec, stat.tid);
                        printed++;
                }
        }

        return printed;
}

//==============================================================================
/**
 * @brief Function prints screen: summary and as many processes as fit to the
 *        terminal, the number of not shown processes is printed in last line.
 */
//==============================================================================
static void print_screen(const char *name)
{
        get_terminal_size();

        u32_t uptime = get_uptime_ms() / 1000;
        u32_t udays = (uptime / (3600 * 24));
        u32_t uhrs = (uptime / 3600) % 24;
        u32_t umins = (uptime / 60) % 60;

        // screen is overwritten (not cleared): no flicker
        printf(VT100_CURSOR_HOME);

        avg_CPU_load_t avg = {0, 0, 0, 0};
        get_average_CPU_load(&avg);

        printf("%s - %ud %u:%02u up, avg. load %%: %d.%d, %d.%d, %d.%d" VT100_ERASE_LINE_END "\n", name, udays, uhrs,
                umins, avg.avg1min / 10, avg.avg1min % 10, avg.avg5min / 10, avg.avg5min % 10, avg.avg15min / 10,
                avg.avg15min % 10);

        get_memory_usage_details(&global->mem);

        printf("B Mem: %d total, %d used, %d free" VT100_ERASE_LINE_END "\n", global->mem.memory_size,
                global->mem.used_memory, global->mem.free_memory);

        printf("%d static, %d kernel, %d filesystems" VT100_ERASE_LINE_END "\n", global->mem.static_memory_usage,
                global->mem.kernel_memory_usage, global->mem.filesystems_memory_usage);

        printf("%d shared, %d cached, %d modules" VT100_ERASE_LINE_END "\n", global->mem.shared_memory_usage,
                global->mem.cached_memory_usage, global->mem.modules_memory_usage);

        printf("%d network, %d programs" VT100_ERASE_LINE_END "\n", global->mem.network_memory_usage,
                global->mem.programs_memory_usage);

        printf(VT100_ERASE_LINE_END "\n");

        printf(VT100_FONT_COLOR_BLACK VT100_BACK_COLOR_WHITE
                "PID   UID PR   MEMBS  STKSZ %%STU  %%CPU  SCPS TH RES CMD%*s" VT100_RESET_ATTRIBUTES "\n",
                max(global->cols - 1 - 55, 0), "");

        // number of processes, first shown process is limited to the end of list
        global->pstat.cmdline_buf = global->cmdline;
        global->pstat.cmdline_len = sizeof(global->cmdline);

        int total = 0;
        while (process_stat_seek(total, &global->pstat) == 0) {
                total++;
        }

        // lines of processes: last line is reserved for number of not shown processes
        int lines = global->rows - HEADER_LINES - 1;
        global->first = max(min(global->first, total - (lines - 1)), 0);

        if (global->first > 0) {
                printf(ELLIPSIS " %d above" VT100_ERASE_LINE_END "\n", global->first);
                lines--;
        }

        int shown = 0;
        int hidden = 0;

        for (int seek = global->first; process_stat_seek(seek, &global->pstat) == 0; seek++) {
                if (lines > 0) {
                        lines -= print_process(lines);
                        shown++;

                        if (global->show_threads) {
                                lines -= print_threads(lines);
                        }
                } else {
                        hidden++;
                }
        }

        global->page = max(shown, 1);

        if (hidden > 0) {
                printf(ELLIPSIS " %d more" VT100_ERASE_LINE_END, hidden);
        }

        printf(ERASE_DOWN);
        fflush(stdout);
}

//==============================================================================
/**
 * @brief Function reads key (not blocking). Keys Arrow Up/Down and Page
 *        Up/Down are lines of TTY (e.g. "\033^[5~\n" in line mode).
 *
 * @return Key, KEY_* or EOF.
 */
//==============================================================================
static int read_key(void)
{
        ioctl(fileno(stdin), IOCTL_VFS__NON_BLOCKING_RD_MODE);
        clearerr(stdin);

        int key = getchar();

        if (key == '\033') {
                char seq[8];
                size_t len = 0;
                int c;

                while ((len < sizeof(seq) - 1) and ((c = getchar()) != EOF) and (c != '\n')) {
                        seq[len++] = c;
                }
                seq[len] = '\0';

                if (isstreq(seq, &VT100_ARROW_UP_STDOUT[1])) {
                        key = KEY_UP;
                } else if (isstreq(seq, &VT100_ARROW_DOWN_STDOUT[1])) {
                        key = KEY_DOWN;
                } else if (isstreq(seq, &VT100_PGUP_STDOUT[1])) {
                        key = KEY_PAGE_UP;
                } else if (isstreq(seq, &VT100_PGDN_STDOUT[1])) {
                        key = KEY_PAGE_DOWN;
                } else {
                        key = EOF;
                }
        } else if (key == ',') {
                key = KEY_PAGE_UP;
        } else if (key == '.') {
                key = KEY_PAGE_DOWN;
        }

        ioctl(fileno(stdin), IOCTL_VFS__DEFAULT_RD_MODE);
        return key;
}

//==============================================================================
/**
 * @brief Main function
 */
//==============================================================================
int main(int argc, char *argv[])
{
        global->refresh_inteval_s = REFRESH_INTERVAL_SEC;

        for (int i = 1; i < argc; i++) {
                if (isstreq(argv[i], "-t")) {
                        global->show_threads = true;
                } else if (isstreq(argv[i], "-n") and (i + 1 < argc)) {
                        global->iterations = atoi(argv[++i]);
                } else if (isstreq(argv[i], "-w") and (i + 1 < argc)) {
                        global->opt_cols = atoi(argv[++i]);
                } else if (isstreq(argv[i], "-r") and (i + 1 < argc)) {
                        global->opt_rows = atoi(argv[++i]);
                } else {
                        printf("Usage: %s [-t] [-n <refreshes>] [-w <columns>] [-r <rows>]\n", argv[0]);
                        puts("  -t   show threads");
                        puts("  -n   number of refreshes, then exit (default: until q)");
                        puts("  -w   columns, -r rows (default: size reported by terminal, otherwise 80x24)");
                        puts("Keys: q - quit, k - kill process, i - refresh interval, c - full commands,");
                        puts("      arrows and Page Up/Down (also , .) - scroll");
                        return EXIT_FAILURE;
                }
        }

        ioctl(fileno(stdin), IOCTL_TTY__ECHO_OFF);
        ioctl(fileno(stdout), IOCTL_TTY__CLEAR_SCR);
        printf(VT100_CLEAR_SCREEN);

        int key = ' ';
        int refreshes = 0;
        clock_t timer = -(clock() + global->refresh_inteval_s);

        while ((key != 'q') && (key != '\0') && (key != ETX)) {

                key = read_key();

                bool redraw = true;
                switch (key) {
                case KEY_UP:
                        global->first--;
                        break;
                case KEY_DOWN:
                        global->first++;
                        break;
                case KEY_PAGE_UP:
                        global->first -= global->page;
                        break;
                case KEY_PAGE_DOWN:
                        global->first += global->page;
                        break;
                case 'c':
                        global->full_cmd = not global->full_cmd;
                        break;
                default:
                        redraw = (key != EOF) and strchr("qki", key);
                        break;
                }

                global->first = max(global->first, 0);

                if (not redraw and key != ETX) {
                        if ((clock() - timer) < global->refresh_inteval_s) {
                                msleep(KEY_READ_INTERVAL_SEC);
                                continue;
                        } else {
                                timer = clock();
                        }
                }

                print_screen(argv[0]);

                if ((global->iterations > 0) and (++refreshes >= global->iterations)) {
                        break;
                }

                if (key == 'k') {
                        printf(MSG_LINE_POS);
                        printf("Kill PID: ");
                        fflush(stdout);

                        ioctl(fileno(stdin), IOCTL_TTY__ECHO_ON);

                        int pid = 0;
                        scanf("%d", &pid);

                        if (process_kill(pid) != 0) {
                                int e = errno;
                                printf(MSG_LINE_POS);
                                puts(strerror(e));
                                errno = 0;
                                sleep(2);
                        }

                        ioctl(fileno(stdin), IOCTL_TTY__ECHO_OFF);

                } else if (key == 'i') {
                        printf(MSG_LINE_POS);
                        printf("Refresh interval: ");
                        fflush(stdout);

                        ioctl(fileno(stdin), IOCTL_TTY__ECHO_ON);

                        scanf("%u", &global->refresh_inteval_s);
                        global->refresh_inteval_s *= CLOCKS_PER_SEC;
                        global->refresh_inteval_s = max(global->refresh_inteval_s, 1000);

                        ioctl(fileno(stdin), IOCTL_TTY__ECHO_OFF);

                } else if (key == 'q' or key == ETX) {
                        break;
                }
        }

        // prompt of shell below the last line
        printf("\n");
        ioctl(fileno(stdin), IOCTL_TTY__ECHO_ON);

        return 0;
}

/*==============================================================================
  End of file
==============================================================================*/
