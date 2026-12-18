/*==============================================================================
File    crontab.c

Author  Daniel Zorychta

Brief   Manage tables of users for crond.

        Privileged program: runs as root, users manage only their own table
        (root: tables of all users by option -u). Table of user is the file
        <spool>/<user> (default /var/spool/cron), crond reads it every
        minute. Time fields are checked before the table is installed.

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
#include <sys/stat.h>
#include <dnx/misc.h>
#include <dnx/thread.h>
#include <auth.h>
#include "cronparse.h" // packages/dnx/apps/crond

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define LINE_SIZE      256
#define MAX_TABLE_SIZE 8192
#define DEFAULT_EDITOR "nano"

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
typedef enum {
        ACTION_NONE,
        ACTION_INSTALL,
        ACTION_LIST,
        ACTION_REMOVE,
        ACTION_EDIT,
} action_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        char line[LINE_SIZE];
        char table[160];
        char tmp[64];
        auth_user_t caller;
        auth_user_t user;
        const char *spool;
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS_FLAGS(crontab, STACK_DEPTH_LOW, NULL, PROGRAM_FLAG_PRIVILEGED);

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
        printf("Usage: %s [-u USER] [-d DIR] {FILE | - | -l | -r | -e [EDITOR]}\n", name);
        printf("Manage cron table of user (crond).\n");
        printf("  FILE, -    install table from file or stdin\n");
        printf("  -l         print table\n");
        printf("  -r         remove table\n");
        printf("  -e EDITOR  edit table (default editor: " DEFAULT_EDITOR ")\n");
        printf("  -u USER    table of other user (root only)\n");
        printf("  -d DIR     directory of tables (default " CRON_DEFAULT_SPOOL ")\n");
        printf("Line: MIN HOUR DOM MONTH DOW COMMAND (or @reboot, @hourly, @daily, ...)\n");
}

//==============================================================================
/**
 * @brief  Check table: each not empty line must have valid time fields and command.
 *
 * @param  path         table file
 * @param  name         name of table in messages
 *
 * @return Number of errors (-1: file not read).
 */
//==============================================================================
static int check_table(const char *path, const char *name)
{
        FILE *f = isstreq(path, "-") ? stdin : fopen(path, "r");
        if (not f) {
                fprintf(stderr, "crontab: %s: %s\n", path, strerror(errno));
                return -1;
        }

        int errors = 0;
        int lineno = 0;

        while (fgets(global->line, sizeof(global->line), f)) {
                lineno++;
                global->line[strcspn(global->line, "\r\n")] = '\0';

                const char *s = global->line;
                while ((*s == ' ') or (*s == '\t')) {
                        s++;
                }

                /* environment assignment (NAME=value) is ignored by crond */
                size_t var = strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_");
                if ((*s == '#') or (*s == '\0') or ((var > 0) and (s[var] == '='))) {
                        continue;
                }

                cron_time_t t;
                if (not cron_parse_time(&s, &t) or (*s == '\0')) {
                        fprintf(stderr, "crontab: %s:%d: invalid line: %s\n", name, lineno, global->line);
                        errors++;
                }
        }

        if (f != stdin) {
                fclose(f);
        }

        return errors;
}

//==============================================================================
/**
 * @brief  Copy file.
 *
 * @param  src          source path ('-': stdin)
 * @param  dst          destination path
 *
 * @return true on success.
 */
//==============================================================================
static bool copy_file(const char *src, const char *dst)
{
        FILE *in = isstreq(src, "-") ? stdin : fopen(src, "r");
        if (not in) {
                fprintf(stderr, "crontab: %s: %s\n", src, strerror(errno));
                return false;
        }

        FILE *out = fopen(dst, "w");
        if (not out) {
                fprintf(stderr, "crontab: %s: %s\n", dst, strerror(errno));
                if (in != stdin) {
                        fclose(in);
                }
                return false;
        }

        bool ok = true;
        size_t total = 0;
        size_t n;
        while ((n = fread(global->line, 1, sizeof(global->line), in)) > 0) {
                total += n;
                if ((total > MAX_TABLE_SIZE) or (fwrite(global->line, 1, n, out) != n)) {
                        fprintf(stderr, "crontab: %s: %s\n", dst,
                                (total > MAX_TABLE_SIZE) ? "table too big" : strerror(errno));
                        ok = false;
                        break;
                }
        }

        if (fclose(out) != 0) {
                ok = false;
        }

        if (in != stdin) {
                fclose(in);
        }

        return ok;
}

//==============================================================================
/**
 * @brief  Install table.
 *
 * @param  src          source file (checked)
 *
 * @return Exit status.
 */
//==============================================================================
static int install(const char *src)
{
        /* parent directories (e.g. /var/spool) are created too */
        strlcpy(global->tmp, global->spool, sizeof(global->tmp));
        for (char *p = global->tmp + 1; *p; p++) {
                if (*p == '/') {
                        *p = '\0';
                        mkdir(global->tmp, 0755);
                        *p = '/';
                }
        }
        mkdir(global->spool, 0700);

        /* table is written to temporary file and renamed (crond never reads partial table) */
        snprintf(global->tmp, sizeof(global->tmp), "%s/.%s.new", global->spool, global->user.name);

        if (not copy_file(src, global->tmp)) {
                remove(global->tmp);
                return EXIT_FAILURE;
        }

        if (check_table(global->tmp, isstreq(src, "-") ? "stdin" : src) != 0) {
                remove(global->tmp);
                fprintf(stderr, "crontab: errors in table, not installed\n");
                return EXIT_FAILURE;
        }

        chmod(global->tmp, 0600);
        remove(global->table);

        if (rename(global->tmp, global->table) != 0) {
                fprintf(stderr, "crontab: %s: %s\n", global->table, strerror(errno));
                remove(global->tmp);
                return EXIT_FAILURE;
        }

        return EXIT_SUCCESS;
}

//==============================================================================
/**
 * @brief  Edit table: copy in /tmp edited by the caller, then installed.
 *
 * @param  editor       editor program
 *
 * @return Exit status.
 */
//==============================================================================
static int edit(const char *editor)
{
        strlcpy(global->tmp, P_tmpdir "/crontabXXXXXX", sizeof(global->tmp));
        int fd = mkstemp(global->tmp);
        if (fd < 0) {
                fprintf(stderr, "crontab: %s: %s\n", P_tmpdir, strerror(errno));
                return EXIT_FAILURE;
        }
        close(fd);

        struct stat st;
        if (stat(global->table, &st) == 0) {
                copy_file(global->table, global->tmp);
        }

        /* the editor runs with rights of the caller */
        chown(global->tmp, global->caller.uid, global->caller.gid);

        size_t len = strlen(editor) + strlen(global->tmp) + 2;
        char *cmd = malloc(len);
        if (not cmd) {
                remove(global->tmp);
                return EXIT_FAILURE;
        }
        snprintf(cmd, len, "%s %s", editor, global->tmp);

        char cwd[64];
        if (not getcwd(cwd, sizeof(cwd))) {
                strcpy(cwd, "/");
        }

        process_attr_t attr = {
                .fd_stdin = 0,
                .fd_stdout = 1,
                .fd_stderr = 2,
                .cwd = cwd,
                .priority = PRIORITY_NORMAL,
                .detached = false,
        };

        int status = -1;
        pid_t pid = process_create_as(cmd, &attr, global->caller.uid, global->caller.gid);
        if ((pid == 0) and (errno == ENOSYS)) {
                pid = process_create(cmd, &attr);
        }

        if (pid) {
                process_wait(pid, &status, MAX_DELAY_MS);
        } else {
                fprintf(stderr, "crontab: %s: %s\n", editor, strerror(errno));
        }

        free(cmd);

        int ret = EXIT_FAILURE;
        if (status == 0) {
                ret = install(global->tmp);
        }

        remove(global->tmp);

        return ret;
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        action_t action = ACTION_NONE;
        const char *file = NULL;
        const char *user = NULL;
        const char *editor = DEFAULT_EDITOR;

        global->spool = CRON_DEFAULT_SPOOL;

        for (int i = 1; i < argc; i++) {
                const char *a = argv[i];

                if (isstreq(a, "-u") and (i + 1 < argc)) {
                        user = argv[++i];
                } else if (isstreq(a, "-d") and (i + 1 < argc)) {
                        global->spool = argv[++i];
                } else if (isstreq(a, "-l")) {
                        action = ACTION_LIST;
                } else if (isstreq(a, "-r")) {
                        action = ACTION_REMOVE;
                } else if (isstreq(a, "-e")) {
                        action = ACTION_EDIT;
                        if ((i + 1 < argc) and (argv[i + 1][0] != '-')) {
                                editor = argv[++i];
                        }
                } else if (isstreq(a, "-h") or isstreq(a, "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else if (isstreq(a, "-") or (a[0] != '-')) {
                        action = ACTION_INSTALL;
                        file = a;
                } else {
                        fprintf(stderr, "crontab: invalid option '%s' (-h: help)\n", a);
                        return EXIT_FAILURE;
                }
        }

        if (action == ACTION_NONE) {
                print_help(argv[0]);
                return EXIT_FAILURE;
        }

        /* caller (real user ID): program runs as root */
        uid_t uid = getuid();
        if (auth_get_user(NULL, uid, &global->caller) != 0) {
                if (uid != 0) {
                        fprintf(stderr, "crontab: unknown user ID %d\n", (int)uid);
                        return EXIT_FAILURE;
                }
                memset(&global->caller, 0, sizeof(global->caller));
                strlcpy(global->caller.name, "root", sizeof(global->caller.name));
        }

        if (user and not isstreq(user, global->caller.name)) {
                if (uid != 0) {
                        fprintf(stderr, "crontab: only root can manage table of other user\n");
                        return EXIT_FAILURE;
                }
                if ((auth_get_user(user, 0, &global->user) != 0) and not isstreq(user, "root")) {
                        fprintf(stderr, "crontab: unknown user '%s'\n", user);
                        return EXIT_FAILURE;
                }
                strlcpy(global->user.name, user, sizeof(global->user.name));
        } else {
                global->user = global->caller;
        }

        if (strchr(global->user.name, '/') or (global->user.name[0] == '.')) {
                return EXIT_FAILURE;
        }

        snprintf(global->table, sizeof(global->table), "%s/%s", global->spool, global->user.name);

        switch (action) {
        case ACTION_LIST: {
                FILE *f = fopen(global->table, "r");
                if (not f) {
                        fprintf(stderr, "crontab: no table of %s\n", global->user.name);
                        return EXIT_FAILURE;
                }
                size_t n;
                while ((n = fread(global->line, 1, sizeof(global->line), f)) > 0) {
                        fwrite(global->line, 1, n, stdout);
                }
                fclose(f);
                return EXIT_SUCCESS;
        }

        case ACTION_REMOVE:
                if (remove(global->table) != 0) {
                        fprintf(stderr, "crontab: no table of %s\n", global->user.name);
                        return EXIT_FAILURE;
                }
                return EXIT_SUCCESS;

        case ACTION_EDIT:
                return edit(editor);

        case ACTION_INSTALL:
                /* caller must be able to read source file (program runs as root) */
                if (not isstreq(file, "-") and (uid != 0)) {
                        struct stat st;
                        if (stat(file, &st) != 0) {
                                fprintf(stderr, "crontab: %s: %s\n", file, strerror(errno));
                                return EXIT_FAILURE;
                        }
                        bool readable = (st.st_uid == uid)          ? (st.st_mode & S_IRUSR)
                                : (st.st_gid == global->caller.gid) ? (st.st_mode & S_IRGRP)
                                                                    : (st.st_mode & S_IROTH);
                        if (not readable) {
                                fprintf(stderr, "crontab: %s: %s\n", file, strerror(EACCES));
                                return EXIT_FAILURE;
                        }
                }
                return install(file);

        default:
                return EXIT_FAILURE;
        }
}

/*==============================================================================
  End of file
==============================================================================*/
