/*==============================================================================
File    syslogd.c

Author  Daniel Zorychta

Brief   System log daemon.

        Messages of programs (syslog(), program logger) are received as
        datagrams "<PRI>TAG[PID]: MESSAGE" on the UDS socket _PATH_LOG
        (syslog.h) and written to the log file as lines
        "Mmm dd hh:mm:ss HOST FACILITY.LEVEL TAG[PID]: MESSAGE". The file is
        rotated when it reaches the selected size (FILE.0 is the newest
        rotated file). Messages can be forwarded to a remote syslog server
        (UDP, RFC 3164) and the kernel log (dmesg) can be copied to the log.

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
#include <time.h>
#include <syslog.h>
#include <unistd.h>
#include <sys/stat.h>
#include <dnx/misc.h>
#include <dnx/net.h>
#include <dnx/os.h>
#include <dnx/thread.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define DEFAULT_FILE     "/var/log/messages"
#define DEFAULT_SIZE_KIB 64
#define DEFAULT_ROTATE   1
#define REMOTE_PORT      514
#define MSG_SIZE         288
#define LINE_SIZE        384
#define HOST_SIZE        32
#define RECV_TIMEOUT_MS  500
#define RESOLVE_RETRY_S  30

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
        char msg[MSG_SIZE];
        char ktext[MSG_SIZE];
        char line[LINE_SIZE];
        char host[HOST_SIZE];
        const char *file;
        const char *socket_path;
        const char *remote;
        FILE *log;
        SOCKET *sock;
        SOCKET *rsock;
        NET_INET_sockaddr_t raddr;
        time_t resolve_time;
        bool raddr_valid;
        bool local;
        bool kernel;
        bool to_stdout;
        int level;
        u32_t max_size;
        u32_t size;
        int rotate;
        struct timeval klog_time;
};

static const char *const FACILITY[] = {
        "kern",
        "user",
        "mail",
        "daemon",
        "auth",
        "syslog",
        "lpr",
        "news",
        "uucp",
        "cron",
        "authpriv",
        "ftp",
        "ntp",
        "audit",
        "alert",
        "clock",
        "local0",
        "local1",
        "local2",
        "local3",
        "local4",
        "local5",
        "local6",
        "local7",
};

static const char *const LEVEL[] = {"emerg", "alert", "crit", "err", "warning", "notice", "info", "debug"};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(syslogd, STACK_DEPTH_LOW);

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
        printf("Usage: %s [OPTION]...\n", name);
        printf("System log daemon: messages of syslog() and logger written to file.\n");
        printf("  -O FILE         log file (default " DEFAULT_FILE "), '-': stdout\n");
        printf("  -s KIB          rotate file at size (default %u KiB), 0: no rotation\n", DEFAULT_SIZE_KIB);
        printf("  -b N            number of rotated files FILE.0..FILE.N-1 (default %u)\n", DEFAULT_ROTATE);
        printf("  -R HOST[:PORT]  forward messages to remote syslog server (UDP %u)\n", REMOTE_PORT);
        printf("  -L              log to file also with -R\n");
        printf("  -K              copy messages of the kernel log (dmesg)\n");
        printf("  -l N            log only messages with level <= N (0..7, default 7)\n");
        printf("  -S PATH         socket (default " _PATH_LOG ")\n");
        printf("Process finishes by kill (TERM).\n");
}

//==============================================================================
/**
 * @brief  Create parent directories of file.
 *
 * @param  path         file path
 */
//==============================================================================
static void make_parent_dirs(const char *path)
{
        char *dir = strdup(path);
        if (dir) {
                for (char *p = dir + 1; *p; p++) {
                        if (*p == '/') {
                                *p = '\0';
                                mkdir(dir, 0755);
                                *p = '/';
                        }
                }
                free(dir);
        }
}

//==============================================================================
/**
 * @brief  Open log file (append).
 *
 * @return true on success.
 */
//==============================================================================
static bool open_log(void)
{
        if (global->to_stdout) {
                return true;
        }

        global->log = fopen(global->file, "a");
        if (not global->log) {
                make_parent_dirs(global->file);
                global->log = fopen(global->file, "a");
        }

        if (global->log) {
                fseek(global->log, 0, SEEK_END);
                long pos = ftell(global->log);
                global->size = (pos > 0) ? (u32_t)pos : 0;
        }

        return global->log != NULL;
}

//==============================================================================
/**
 * @brief  Rotate log file: FILE.N-2 -> FILE.N-1, ..., FILE -> FILE.0.
 */
//==============================================================================
static void rotate_log(void)
{
        fclose(global->log);
        global->log = NULL;

        size_t len = strlen(global->file) + 8;
        char *from = malloc(len);
        char *to = malloc(len);

        if (from and to) {
                if (global->rotate > 0) {
                        snprintf(to, len, "%s.%d", global->file, global->rotate - 1);
                        remove(to);

                        for (int i = global->rotate - 2; i >= 0; i--) {
                                snprintf(from, len, "%s.%d", global->file, i);
                                snprintf(to, len, "%s.%d", global->file, i + 1);
                                rename(from, to);
                        }

                        snprintf(to, len, "%s.0", global->file);
                        rename(global->file, to);
                } else {
                        remove(global->file);
                }
        }

        free(from);
        free(to);

        open_log();
}

//==============================================================================
/**
 * @brief  Resolve address of remote server.
 *
 * @return true when address is known.
 */
//==============================================================================
static bool resolve_remote(void)
{
        if (global->raddr_valid or not global->remote) {
                return global->raddr_valid;
        }

        time_t now = time(NULL);
        if ((global->resolve_time != 0) and ((now - global->resolve_time) < RESOLVE_RETRY_S)) {
                return false;
        }
        global->resolve_time = now ? now : 1;

        char host[64];
        strlcpy(host, global->remote, sizeof(host));
        u16_t port = REMOTE_PORT;
        char *colon = strchr(host, ':');
        if (colon) {
                *colon = '\0';
                port = atoi(colon + 1);
        }

        unsigned a, b, c, d;
        char end;
        if (sscanf(host, "%u.%u.%u.%u%c", &a, &b, &c, &d, &end) == 4) {
                global->raddr.addr = NET_INET_IPv4(a, b, c, d);
        } else if (get_host_by_name("inet", host, &global->raddr, sizeof(global->raddr)) != 0) {
                return false;
        }

        global->raddr.port = port;

        if (not global->rsock) {
                global->rsock = socket_open("inet", NET_SOCKET_TYPE__DATAGRAM, 0);
        }

        global->raddr_valid = global->rsock != NULL;

        return global->raddr_valid;
}

//==============================================================================
/**
 * @brief  Write message to the log.
 *
 * @param  pri          priority (facility and level)
 * @param  text         message: "TAG[PID]: MESSAGE"
 */
//==============================================================================
static void log_message(int pri, const char *text)
{
        if (LOG_PRI(pri) > global->level) {
                return;
        }

        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);

        char stamp[20];
        strftime(stamp, sizeof(stamp), "%b %d %H:%M:%S", &tm);
        if (stamp[4] == '0') {
                stamp[4] = ' '; // day as in RFC 3164: "Dec  7"
        }

        int fac = LOG_FAC(pri);
        const char *fname = (fac < (int)ARRAY_SIZE(FACILITY)) ? FACILITY[fac] : "user";

        if (global->remote and resolve_remote()) {
                int n = snprintf(global->line, sizeof(global->line), "<%d>%s %s %s", pri, stamp, global->host,
                        text);
                if (n > 0) {
                        socket_sendto(global->rsock, global->line, min((size_t)n, sizeof(global->line) - 1),
                                NET_FLAGS__COPY, &global->raddr, sizeof(global->raddr));
                }
        }

        if (global->remote and not global->local) {
                return;
        }

        int n = snprintf(global->line, sizeof(global->line), "%s %s %s.%s %s\n", stamp, global->host, fname,
                LEVEL[LOG_PRI(pri)], text);
        if (n <= 0) {
                return;
        }
        if (n >= (int)sizeof(global->line)) {
                n = sizeof(global->line) - 1;
                global->line[n - 1] = '\n';
        }

        if (global->to_stdout) {
                fwrite(global->line, 1, n, stdout);
                return;
        }

        if (not global->log and not open_log()) {
                return;
        }

        if (fwrite(global->line, 1, n, global->log) != (size_t)n) {
                /* file system removed or full: file opened again at next message */
                fclose(global->log);
                global->log = NULL;
                return;
        }

        fflush(global->log);
        global->size += n;

        if ((global->max_size > 0) and (global->size >= global->max_size)) {
                rotate_log();
        }
}

//==============================================================================
/**
 * @brief  Parse received datagram and log it.
 *
 * @param  len          length of message in global->msg
 */
//==============================================================================
static void handle_datagram(size_t len)
{
        global->msg[len] = '\0';

        /* control characters (e.g. new lines) are replaced by spaces */
        for (size_t i = 0; i < len; i++) {
                if (iscntrl((unsigned char)global->msg[i])) {
                        global->msg[i] = ' ';
                }
        }

        int pri = LOG_USER | LOG_NOTICE;
        const char *text = global->msg;

        if (text[0] == '<') {
                char *end;
                long v = strtol(text + 1, &end, 10);
                if ((*end == '>') and (end > text + 1) and (v >= 0) and (v <= (LOG_FACMASK | LOG_PRIMASK))) {
                        pri = v;
                        text = end + 1;
                }
        }

        if (*text) {
                log_message(pri, text);
        }
}

//==============================================================================
/**
 * @brief  Copy new messages of kernel log.
 */
//==============================================================================
static void copy_kernel_log(void)
{
        struct timeval t;
        int n = 0;

        while ((n < 16) and syslog_read(global->msg, sizeof(global->msg) - 16, &global->klog_time, &t)) {
                global->klog_time = t;

                char *text = global->ktext;
                snprintf(text, sizeof(global->ktext), "kernel: %s", global->msg);
                size_t len = strlen(text);
                while (len and (text[len - 1] == '\n')) {
                        text[--len] = '\0';
                }

                log_message(LOG_KERN | LOG_NOTICE, text);
                n++;
        }
}

//==============================================================================
/**
 * @brief  Open UDS socket of daemon.
 *
 * @return true on success.
 */
//==============================================================================
static bool open_socket(void)
{
        global->sock = socket_open("unix", NET_SOCKET_TYPE__DATAGRAM, 0);
        if (not global->sock) {
                fprintf(stderr, "syslogd: socket: %s\n", strerror(errno));
                return false;
        }

        NET_UDS_sockaddr_t addr;
        memset(&addr, 0, sizeof(addr));
        strlcpy(addr.path, global->socket_path, sizeof(addr.path));

        /* socket file of previous instance */
        remove(global->socket_path);
        make_parent_dirs(global->socket_path);

        if (socket_bind(global->sock, &addr, sizeof(addr)) != 0) {
                fprintf(stderr, "syslogd: %s: %s\n", global->socket_path, strerror(errno));
                return false;
        }

        /* all users can log */
        chmod(global->socket_path, 0666);

        socket_set_recv_timeout(global->sock, RECV_TIMEOUT_MS);

        return true;
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        global->file = DEFAULT_FILE;
        global->socket_path = _PATH_LOG;
        global->max_size = DEFAULT_SIZE_KIB * 1024;
        global->rotate = DEFAULT_ROTATE;
        global->level = LOG_DEBUG;

        for (int i = 1; i < argc; i++) {
                const char *a = argv[i];
                bool has_arg = (i + 1 < argc);

                if (isstreq(a, "-O") and has_arg) {
                        global->file = argv[++i];
                } else if (isstreq(a, "-s") and has_arg) {
                        global->max_size = atoi(argv[++i]) * 1024;
                } else if (isstreq(a, "-b") and has_arg) {
                        int n = atoi(argv[++i]);
                        global->rotate = max(0, min(99, n));
                } else if (isstreq(a, "-R") and has_arg) {
                        global->remote = argv[++i];
                } else if (isstreq(a, "-L")) {
                        global->local = true;
                } else if (isstreq(a, "-K")) {
                        global->kernel = true;
                } else if (isstreq(a, "-l") and has_arg) {
                        int n = atoi(argv[++i]);
                        global->level = max(0, min(7, n));
                } else if (isstreq(a, "-S") and has_arg) {
                        global->socket_path = argv[++i];
                } else if (isstreq(a, "-n")) {
                        // foreground: daemon always runs in foreground
                } else if (isstreq(a, "-h") or isstreq(a, "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else {
                        fprintf(stderr, "syslogd: invalid option '%s' (-h: help)\n", a);
                        return EXIT_FAILURE;
                }
        }

        global->to_stdout = isstreq(global->file, "-");

        if (get_host_name(global->host, sizeof(global->host)) != 0 or global->host[0] == '\0') {
                strlcpy(global->host, "dnx", sizeof(global->host));
        }

        if (not open_socket()) {
                return EXIT_FAILURE;
        }

        if ((not global->remote or global->local) and not open_log()) {
                fprintf(stderr, "syslogd: %s: %s\n", global->file, strerror(errno));
        }

        /* kernel messages from now on */
        if (global->kernel) {
                struct timeval t;
                while (syslog_read(global->msg, sizeof(global->msg), &global->klog_time, &t)) {
                        global->klog_time = t;
                }
        }

        log_message(LOG_SYSLOG | LOG_INFO, "syslogd: started");

        while (not process_is_terminate_requested()) {
                NET_UDS_sockaddr_t from;
                int n = socket_recvfrom(global->sock, global->msg, sizeof(global->msg) - 1, NET_FLAGS__NONE,
                        &from, sizeof(from));
                if (n > 0) {
                        handle_datagram(n);
                }

                if (global->kernel) {
                        copy_kernel_log();
                }
        }

        log_message(LOG_SYSLOG | LOG_INFO, "syslogd: exiting");

        socket_close(global->sock);
        remove(global->socket_path);

        if (global->rsock) {
                socket_close(global->rsock);
        }

        if (global->log) {
                fclose(global->log);
        }

        return EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
