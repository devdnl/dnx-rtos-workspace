/*==============================================================================
File    crond.c

Author  Daniel Zorychta

Brief   Daemon that runs scheduled commands (cron).

        Tables: system table (default /etc/crontab, lines with user name:
        "min hour dom month dow user command") and tables of users in the
        spool directory (default /var/spool/cron/<user>, lines without user
        name, managed by program crontab). Tables are read again every
        minute. Commands are started by the shell of the system()
        (__LIBC_SYSTEM_PROG__) as the user of the table in its home
        directory, output of a command (stdout and stderr) is written to the
        system log (syslog(), program syslogd) when the command finishes.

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
#include <time.h>
#include <dirent.h>
#include <fcntl.h>
#include <syslog.h>
#include <unistd.h>
#include <sys/stat.h>
#include <dnx/misc.h>
#include <dnx/thread.h>
#include <auth.h>
#include "cronparse.h"

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define LINE_SIZE        256
#define OUTPUT_DIR       "/run"
#define MAX_OUTPUT_LINES 20
#define MAX_JOBS_RUNNING 8
#define TICK_MS          1000

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
typedef struct job {
        struct job *next;
        cron_time_t time;
        uid_t uid;
        gid_t gid;
        char *user;
        char *home;
        char cmd[]; // command (flexible array)
} job_t;

typedef struct {
        pid_t pid;
        u32_t id;
        char user[AUTH_USER_MAX + 1];
} running_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        char line[LINE_SIZE];
        char path[128];
        const char *table;
        const char *spool;
        job_t *jobs;
        running_t running[MAX_JOBS_RUNNING];
        u32_t signature; // modification times and sizes of tables (reload when changed)
        u32_t job_id;
        bool verbose;
        bool foreground_log;
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(crond, STACK_DEPTH_LOW);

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
        printf("Usage: %s [-v] [-c FILE] [-s DIR]\n", name);
        printf("Run scheduled commands of cron tables.\n");
        printf("  -c FILE  system table with user field (default " CRON_DEFAULT_TABLE ")\n");
        printf("  -s DIR   directory of user tables (default " CRON_DEFAULT_SPOOL ")\n");
        printf("  -v       log every started command\n");
        printf("Line: MIN HOUR DOM MONTH DOW [USER] COMMAND, or @reboot, @hourly, @daily,\n");
        printf("@weekly, @monthly, @yearly instead of time fields. Process finishes by kill (TERM).\n");
}

//==============================================================================
/**
 * @brief  Free table of jobs.
 */
//==============================================================================
static void free_jobs(void)
{
        while (global->jobs) {
                job_t *job = global->jobs;
                global->jobs = job->next;
                free(job->user);
                free(job->home);
                free(job);
        }
}

//==============================================================================
/**
 * @brief  Add job.
 *
 * @param  t            time specification
 * @param  user         user name
 * @param  cmd          command
 * @param  file         table file (messages)
 * @param  lineno       line number (messages)
 */
//==============================================================================
static void add_job(const cron_time_t *t, const char *user, const char *cmd, const char *file, int lineno)
{
        auth_user_t *acc = malloc(sizeof(auth_user_t));
        if (not acc) {
                return;
        }

        bool found = (auth_get_user(user, 0, acc) == 0);
        if (not found and isstreq(user, "root")) {
                memset(acc, 0, sizeof(*acc)); // root without passwd file
                strlcpy(acc->name, "root", sizeof(acc->name));
                found = true;
        }

        if (not found) {
                syslog(LOG_WARNING, "%s:%d: unknown user '%s'", file, lineno, user);
                free(acc);
                return;
        }

        job_t *job = malloc(sizeof(job_t) + strlen(cmd) + 1);
        if (job) {
                job->time = *t;
                job->uid = acc->uid;
                job->gid = acc->gid;
                job->user = strdup(acc->name);
                job->home = strdup(acc->home[0] ? acc->home : "/");
                strcpy(job->cmd, cmd);

                if (job->user and job->home) {
                        job->next = global->jobs;
                        global->jobs = job;
                } else {
                        free(job->user);
                        free(job->home);
                        free(job);
                }
        }

        free(acc);
}

//==============================================================================
/**
 * @brief  Load table file.
 *
 * @param  file         path
 * @param  user         user of table (NULL: system table with user field)
 */
//==============================================================================
static void load_table(const char *file, const char *user)
{
        FILE *f = fopen(file, "r");
        if (not f) {
                return;
        }

        int lineno = 0;
        while (fgets(global->line, sizeof(global->line), f)) {
                lineno++;

                size_t len = strlen(global->line);
                while (len and ((global->line[len - 1] == '\n') or (global->line[len - 1] == '\r'))) {
                        global->line[--len] = '\0';
                }

                const char *s = global->line;
                while ((*s == ' ') or (*s == '\t')) {
                        s++;
                }

                if ((*s == '#') or (*s == '\0')) {
                        continue;
                }

                /* environment assignments (NAME=value) are not supported: ignored */
                size_t name = strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_");
                if ((name > 0) and (s[name] == '=')) {
                        continue;
                }

                cron_time_t t;
                if (not cron_parse_time(&s, &t)) {
                        syslog(LOG_ERR, "%s:%d: invalid time specification", file, lineno);
                        continue;
                }

                char uname[AUTH_USER_MAX + 1];
                if (user) {
                        strlcpy(uname, user, sizeof(uname));
                } else {
                        size_t ulen = strcspn(s, " \t");
                        if ((ulen == 0) or (ulen >= sizeof(uname)) or (s[ulen] == '\0')) {
                                syslog(LOG_ERR, "%s:%d: missing user or command", file, lineno);
                                continue;
                        }
                        memcpy(uname, s, ulen);
                        uname[ulen] = '\0';
                        s += ulen;
                        while ((*s == ' ') or (*s == '\t')) {
                                s++;
                        }
                }

                if (*s == '\0') {
                        syslog(LOG_ERR, "%s:%d: missing command", file, lineno);
                        continue;
                }

                add_job(&t, uname, s, file, lineno);
        }

        fclose(f);
}

//==============================================================================
/**
 * @brief  Calculate signature of tables (modification times, sizes and names).
 *
 * @return Signature.
 */
//==============================================================================
static u32_t tables_signature(void)
{
        u32_t sig = 0x811C9DC5;
        struct stat st;

        if (stat(global->table, &st) == 0) {
                sig = (sig ^ (u32_t)st.st_mtime) * 16777619;
                sig = (sig ^ (u32_t)st.st_size) * 16777619;
        }

        DIR *dir = opendir(global->spool);
        if (dir) {
                struct dirent *e;
                while ((e = readdir(dir))) {
                        for (const char *c = e->d_name; *c; c++) {
                                sig = (sig ^ (u8_t)*c) * 16777619;
                        }

                        snprintf(global->path, sizeof(global->path), "%s/%s", global->spool, e->d_name);
                        if (stat(global->path, &st) == 0) {
                                sig = (sig ^ (u32_t)st.st_mtime) * 16777619;
                                sig = (sig ^ (u32_t)st.st_size) * 16777619;
                        }
                }
                closedir(dir);
        }

        return sig;
}

//==============================================================================
/**
 * @brief  Load all tables when they were changed.
 *
 * @param  force        load tables also when not changed
 */
//==============================================================================
static void load_tables(bool force)
{
        u32_t sig = tables_signature();
        if (not force and (sig == global->signature)) {
                return;
        }

        global->signature = sig;

        free_jobs();

        load_table(global->table, NULL);

        DIR *dir = opendir(global->spool);
        if (dir) {
                struct dirent *e;
                while ((e = readdir(dir))) {
                        if (e->d_name[0] == '.') {
                                continue;
                        }

                        snprintf(global->path, sizeof(global->path), "%s/%s", global->spool, e->d_name);

                        /* table of user is a file named by user */
                        struct stat st;
                        if ((stat(global->path, &st) == 0) and S_ISREG(st.st_mode)) {
                                char *path = strdup(global->path);
                                if (path) {
                                        load_table(path, e->d_name);
                                        free(path);
                                }
                        }
                }
                closedir(dir);
        }
}

//==============================================================================
/**
 * @brief  Make path of output file of job.
 *
 * @param  id           job ID
 */
//==============================================================================
static const char *output_path(u32_t id)
{
        snprintf(global->path, sizeof(global->path), OUTPUT_DIR "/cron.%lu.out", (unsigned long)id);
        return global->path;
}

//==============================================================================
/**
 * @brief  Start job.
 *
 * @param  job          job
 */
//==============================================================================
static void start_job(const job_t *job)
{
        running_t *slot = NULL;
        for (int i = 0; i < MAX_JOBS_RUNNING; i++) {
                if (global->running[i].pid == 0) {
                        slot = &global->running[i];
                        break;
                }
        }

        if (not slot) {
                syslog(LOG_WARNING, "(%s) too many running commands, skipped: %s", job->user, job->cmd);
                return;
        }

        /* command in single quotes as system() */
        size_t len = strlen(__LIBC_SYSTEM_PROG__) + 4;
        for (const char *p = job->cmd; *p; p++) {
                len += (*p == '\'') ? 4 : 1;
        }

        char *cmd = malloc(len);
        if (not cmd) {
                return;
        }

        char *d = cmd;
        strcpy(d, __LIBC_SYSTEM_PROG__ " '");
        d += strlen(d);
        for (const char *p = job->cmd; *p; p++) {
                if (*p == '\'') {
                        memcpy(d, "'\\''", 4);
                        d += 4;
                } else {
                        *d++ = *p;
                }
        }
        *d++ = '\'';
        *d = '\0';

        u32_t id = ++global->job_id;
        int fd = open(output_path(id), O_RDWR | O_CREAT | O_TRUNC, 0600);
        if (fd < 0) {
                syslog(LOG_ERR, "(%s) CMD (%s) not started: %s: %m", job->user, job->cmd, output_path(id));
                free(cmd);
                return;
        }

        /* stdin: /dev/null or the output file (read at its end: end of file) */
        struct stat st;
        bool null = (stat("/dev/null", &st) == 0) and S_ISCHR(st.st_mode);

        process_attr_t attr = {
                .fd_stdin = null ? -1 : fd,
                .fd_stdout = fd,
                .fd_stderr = fd,
                .p_stdin = null ? "/dev/null" : NULL,
                .p_stdout = NULL,
                .p_stderr = NULL,
                .cwd = job->home,
                .priority = PRIORITY_NORMAL,
                .detached = false,
        };

        pid_t pid = process_create_as(cmd, &attr, job->uid, job->gid);
        if ((pid == 0) and (errno == ENOSYS)) {
                pid = process_create(cmd, &attr);
        }

        close(fd);

        if (pid) {
                slot->pid = pid;
                slot->id = id;
                strlcpy(slot->user, job->user, sizeof(slot->user));

                if (global->verbose) {
                        syslog(LOG_INFO, "(%s) CMD (%s) pid %d", job->user, job->cmd, (int)pid);
                }
        } else {
                syslog(LOG_ERR, "(%s) CMD (%s) not started: %m", job->user, job->cmd);
                remove(output_path(id));
        }

        free(cmd);
}

//==============================================================================
/**
 * @brief  Check finished jobs: output is written to the system log.
 */
//==============================================================================
static void reap_jobs(void)
{
        for (int i = 0; i < MAX_JOBS_RUNNING; i++) {
                running_t *r = &global->running[i];
                if (r->pid == 0) {
                        continue;
                }

                int status = 0;
                if (process_wait(r->pid, &status, 0) != 0) {
                        continue;
                }

                const char *path = output_path(r->id);
                FILE *f = fopen(path, "r");
                if (f) {
                        int lines = 0;
                        while (fgets(global->line, sizeof(global->line), f)) {
                                global->line[strcspn(global->line, "\r\n")] = '\0';
                                if (lines < MAX_OUTPUT_LINES) {
                                        syslog(LOG_INFO, "(%s) pid %d: %s", r->user, (int)r->pid,
                                                global->line);
                                }
                                lines++;
                        }
                        if (lines > MAX_OUTPUT_LINES) {
                                syslog(LOG_INFO, "(%s) pid %d: ... %d lines not logged", r->user, (int)r->pid,
                                        lines - MAX_OUTPUT_LINES);
                        }
                        fclose(f);
                }
                remove(path);

                if (status != 0) {
                        syslog(LOG_WARNING, "(%s) pid %d: exit status %d", r->user, (int)r->pid, status);
                }

                r->pid = 0;
        }
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        global->table = CRON_DEFAULT_TABLE;
        global->spool = CRON_DEFAULT_SPOOL;

        for (int i = 1; i < argc; i++) {
                const char *a = argv[i];

                if (isstreq(a, "-c") and (i + 1 < argc)) {
                        global->table = argv[++i];
                } else if (isstreq(a, "-s") and (i + 1 < argc)) {
                        global->spool = argv[++i];
                } else if (isstreq(a, "-v")) {
                        global->verbose = true;
                } else if (isstreq(a, "-h") or isstreq(a, "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else {
                        fprintf(stderr, "crond: invalid option '%s' (-h: help)\n", a);
                        return EXIT_FAILURE;
                }
        }

        openlog("crond", 0, LOG_CRON);

        if (geteuid() != 0) {
                syslog(LOG_WARNING, "not started by root: commands run as uid %d", (int)geteuid());
        }

        load_tables(true);

        syslog(LOG_INFO, "started");

        for (job_t *job = global->jobs; job; job = job->next) {
                if (job->time.reboot) {
                        start_job(job);
                }
        }

        time_t now = time(NULL);
        long last_minute = now / 60;

        while (not process_is_terminate_requested()) {
                msleep(TICK_MS);

                reap_jobs();

                now = time(NULL);
                long minute = now / 60;
                if (minute == last_minute) {
                        continue;
                }

                /* clock set back: the same minutes are not run again */
                if (minute < last_minute) {
                        last_minute = minute;
                        continue;
                }

                last_minute = minute;

                load_tables(false);

                struct tm tm;
                localtime_r(&now, &tm);

                for (job_t *job = global->jobs; job; job = job->next) {
                        if (cron_match(&job->time, &tm)) {
                                start_job(job);
                        }
                }
        }

        /* running commands are not stopped */
        free_jobs();
        syslog(LOG_INFO, "exiting");
        closelog();

        return EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
