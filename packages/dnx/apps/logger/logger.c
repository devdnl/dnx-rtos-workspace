/*==============================================================================
File    logger.c

Author  Daniel Zorychta

Brief   Send messages to the system log (syslogd).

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
#include <syslog.h>
#include <dnx/misc.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define LINE_SIZE 200

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
typedef struct {
        const char *name;
        int value;
} code_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        char line[LINE_SIZE];
};

static const code_t FACILITY[] = {
        {"kern", LOG_KERN},
        {"user", LOG_USER},
        {"mail", LOG_MAIL},
        {"daemon", LOG_DAEMON},
        {"auth", LOG_AUTH},
        {"syslog", LOG_SYSLOG},
        {"lpr", LOG_LPR},
        {"news", LOG_NEWS},
        {"uucp", LOG_UUCP},
        {"cron", LOG_CRON},
        {"authpriv", LOG_AUTHPRIV},
        {"ftp", LOG_FTP},
        {"local0", LOG_LOCAL0},
        {"local1", LOG_LOCAL1},
        {"local2", LOG_LOCAL2},
        {"local3", LOG_LOCAL3},
        {"local4", LOG_LOCAL4},
        {"local5", LOG_LOCAL5},
        {"local6", LOG_LOCAL6},
        {"local7", LOG_LOCAL7},
};

static const code_t LEVEL[] = {
        {"emerg", LOG_EMERG},
        {"panic", LOG_EMERG},
        {"alert", LOG_ALERT},
        {"crit", LOG_CRIT},
        {"err", LOG_ERR},
        {"error", LOG_ERR},
        {"warning", LOG_WARNING},
        {"warn", LOG_WARNING},
        {"notice", LOG_NOTICE},
        {"info", LOG_INFO},
        {"debug", LOG_DEBUG},
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(logger, STACK_DEPTH_LOW);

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
        printf("Usage: %s [-is] [-t TAG] [-p PRIORITY] [MESSAGE]...\n", name);
        printf("Send MESSAGE (no MESSAGE: lines of stdin) to the system log (syslogd).\n");
        printf("  -t TAG       tag of messages (default: logger)\n");
        printf("  -p PRIORITY  facility.level or level (default user.notice), e.g. daemon.err\n");
        printf("  -i           add process ID\n");
        printf("  -s           print message to stderr too\n");
}

//==============================================================================
/**
 * @brief  Find code by name.
 *
 * @param  tab          table
 * @param  n            number of entries
 * @param  name         name
 * @param  len          length of name
 *
 * @return Code or -1.
 */
//==============================================================================
static int find_code(const code_t *tab, size_t n, const char *name, size_t len)
{
        for (size_t i = 0; i < n; i++) {
                if ((strlen(tab[i].name) == len) and (strncasecmp(tab[i].name, name, len) == 0)) {
                        return tab[i].value;
                }
        }

        return -1;
}

//==============================================================================
/**
 * @brief  Parse priority "facility.level", "level" or number.
 *
 * @param  str          string
 *
 * @return Priority or -1.
 */
//==============================================================================
static int parse_priority(const char *str)
{
        char *end;
        long v = strtol(str, &end, 10);
        if ((end != str) and (*end == '\0')) {
                return ((v >= 0) and (v <= (LOG_FACMASK | LOG_PRIMASK))) ? (int)v : -1;
        }

        int fac = LOG_USER;
        const char *lvl = str;
        const char *dot = strchr(str, '.');
        if (dot) {
                fac = find_code(FACILITY, ARRAY_SIZE(FACILITY), str, dot - str);
                lvl = dot + 1;
        }

        int level = find_code(LEVEL, ARRAY_SIZE(LEVEL), lvl, strlen(lvl));

        return ((fac < 0) or (level < 0)) ? -1 : (fac | level);
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        const char *tag = "logger";
        int pri = LOG_USER | LOG_NOTICE;
        int opt = 0;
        int i;

        for (i = 1; i < argc; i++) {
                const char *a = argv[i];

                if (isstreq(a, "-t") and (i + 1 < argc)) {
                        tag = argv[++i];
                } else if (isstreq(a, "-p") and (i + 1 < argc)) {
                        pri = parse_priority(argv[++i]);
                        if (pri < 0) {
                                fprintf(stderr, "logger: invalid priority '%s'\n", argv[i]);
                                return EXIT_FAILURE;
                        }
                } else if (isstreq(a, "-i")) {
                        opt |= LOG_PID;
                } else if (isstreq(a, "-s")) {
                        opt |= LOG_PERROR;
                } else if (isstreq(a, "-is") or isstreq(a, "-si")) {
                        opt |= LOG_PID | LOG_PERROR;
                } else if (isstreq(a, "-h") or isstreq(a, "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else if (isstreq(a, "--")) {
                        i++;
                        break;
                } else if ((a[0] == '-') and (a[1] != '\0')) {
                        fprintf(stderr, "logger: invalid option '%s' (-h: help)\n", a);
                        return EXIT_FAILURE;
                } else {
                        break;
                }
        }

        openlog(tag, opt | LOG_NDELAY, pri & LOG_FACMASK);

        if (i < argc) {
                global->line[0] = '\0';
                for (int n = i; n < argc; n++) {
                        if (n > i) {
                                strlcat(global->line, " ", sizeof(global->line));
                        }
                        strlcat(global->line, argv[n], sizeof(global->line));
                }

                syslog(pri, "%s", global->line);

        } else {
                while (fgets(global->line, sizeof(global->line), stdin)) {
                        size_t len = strlen(global->line);
                        while (len and ((global->line[len - 1] == '\n') or (global->line[len - 1] == '\r'))) {
                                global->line[--len] = '\0';
                        }

                        if (len) {
                                syslog(pri, "%s", global->line);
                        }
                }
        }

        closelog();

        return EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
