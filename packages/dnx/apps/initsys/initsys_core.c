/*==============================================================================
@file   initsys_core.c

@author Daniel Zorychta

@brief  Service manager of dnx RTOS.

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
#include <stdarg.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <dirent.h>
#include <mntent.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <dnx/misc.h>
#include <dnx/os.h>
#include <dnx/thread.h>
#include <dnx/net.h>
#include <dnx/vt100.h>
#include <dnx/initsys.h>
#include <conf_parser.h>
#include "initsys_core.h"

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define UNITS_DIR            "/etc/init"
#define EMERGENCY_SHELL      "dsh"
#define POLL_PERIOD_MS       200
#define REQUEST_TIMEOUT_MS   1000
#define READY_POLL_MS        50
#define RESTART_DELAY_MS     1000
#define RESTART_DELAY_MAX_MS 30000
#define RESTART_LIMIT        5
#define RESTART_WINDOW_MS    60000
#define STOP_TIMEOUT_MS      3000
#define READY_TIMEOUT_MS     5000
#define ONESHOT_TIMEOUT_MS   30000
#define CONDITION_TIMEOUT_MS 10000
#define KILL_TIMEOUT_MS      2000
#define TERMINATE_ALL_MS     1000
#define PANIC_INFO_DELAY_S   3
#define PATH_LEN             128
#define LINE_LEN             192
#define MAX_PROCESSES        64
#define MAX_MOUNTS           32

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
typedef enum {
        UNIT_DRIVER,
        UNIT_MOUNT,
        UNIT_SERVICE,
} unit_type_t;

typedef enum {
        STATE_INACTIVE,
        STATE_STARTING,
        STATE_ACTIVE,
        STATE_RESTARTING,
        STATE_FAILED,
        STATE_SKIPPED, //!< condition of unit or of required unit is not met
} unit_state_t;

typedef enum {
        RESTART_NO,
        RESTART_ON_FAILURE,
        RESTART_ALWAYS,
} restart_t;

/* only values needed at run time are stored, other keys are read at start */
typedef struct unit {
        struct unit *next;
        struct unit *owner; //!< mount unit of additional units directory, NULL: main directory
        const char *dir;    //!< directory of unit file
        char *name;  //!< file name, e.g. "sd0.driver"
        char *description; //!< text printed at boot, NULL: name is printed
        char *after; //!< required units
        char *wants; //!< optional units
        unit_type_t type;
        unit_state_t state;
        restart_t restart;
        pid_t pid;  //!< process of running service
        int status; //!< last exit status
        u32_t seq;  //!< start order
        u32_t restart_delay;
        u32_t restart_limit;
        u32_t stop_timeout;
        u32_t restarts; //!< restarts in current time window
        clock_t window_start;
        clock_t next_start;
        bool enabled;    //!< started at boot
        bool required;   //!< emergency shell is started when unit fails
        bool was_active; //!< state before restart of required unit
        bool units_loaded; //!< mount: additional units directory is loaded
        bool late;         //!< started after other units (e.g. shells)
} unit_t;

typedef struct {
        const char *dir; //!< main units directory
        unit_t *units;
        u32_t loaded; //!< number of loaded units
        SOCKET *server;
        SOCKET *client;
        u32_t seq;
        bool check; //!< dry run
        bool booting; //!< results of started units are printed
        bool quiet;   //!< welcome line and results are not printed (errors are)
        bool request; //!< start requested by user: conditions are checked again
        bool config_error;
        bool emergency;
        bool halt; //!< reboot or power off is requested
        bool poweroff;
        char path[PATH_LEN];
        char line[LINE_LEN];
} initsys_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/
static bool start_unit(initsys_t *initsys, unit_t *unit);
static bool stop_unit(initsys_t *initsys, unit_t *unit);
static void service_exited(initsys_t *initsys, unit_t *unit, int status);

/*==============================================================================
  Local object definitions
==============================================================================*/
static const char *const TYPE_SUFFIX[] = {".driver", ".mount", ".service"};
static const char *const STATE_NAME[] = {"inactive", "starting", "active", "restarting", "failed", "skipped"};

/*==============================================================================
  Function definitions
==============================================================================*/
//==============================================================================
/**
 * @brief Function prints message of the manager.
 */
//==============================================================================
static void report(const char *fmt, ...)
{
        va_list args;
        va_start(args, fmt);
        printf("initsys: ");
        vprintf(fmt, args);
        printf("\n");
        va_end(args);
}

//==============================================================================
/**
 * @brief Function prints result of unit start at boot.
 */
//==============================================================================
static void report_result(const char *name, const char *description, unit_state_t state)
{
        if (description) {
                name = description;
        }

        switch (state) {
        case STATE_ACTIVE:
                printf("[" VT100_FONT_COLOR_GREEN "  OK  " VT100_RESET_ATTRIBUTES "] %s\n", name);
                break;
        case STATE_SKIPPED:
                printf("[" VT100_FONT_COLOR_YELLOW " SKIP " VT100_RESET_ATTRIBUTES "] %s\n", name);
                break;
        default:
                printf("[" VT100_FONT_COLOR_RED "FAILED" VT100_RESET_ATTRIBUTES "] %s\n", name);
                break;
        }
}

//==============================================================================
/**
 * @brief Function copies next word of list (separated by spaces or commas).
 *        Returns false at end of list.
 */
//==============================================================================
static bool next_word(const char **list, char *word, size_t size)
{
        const char *p = *list;
        if (not p) {
                return false;
        }

        p += strspn(p, " \t,");

        size_t len = strcspn(p, " \t,");
        if (len == 0) {
                return false;
        }

        snprintf(word, size, "%.*s", (int)len, p);
        *list = p + len;

        return true;
}

//==============================================================================
/**
 * @brief Function returns value of key or default value.
 */
//==============================================================================
static const char *get(conf_parser_t *conf, const char *key, const char *def)
{
        const char *value = conf_parser__get_value(conf, key);
        return (value and not isstrempty(value)) ? value : def;
}

//==============================================================================
/**
 * @brief Function returns number of key or default value.
 */
//==============================================================================
static u32_t get_u32(conf_parser_t *conf, const char *key, u32_t def)
{
        const char *value = get(conf, key, NULL);
        return value ? strtoul(value, NULL, 0) : def;
}

//==============================================================================
/**
 * @brief Function opens unit file.
 */
//==============================================================================
static conf_parser_t *open_unit_file(initsys_t *initsys, const char *dir, const char *name)
{
        snprintf(initsys->path, sizeof(initsys->path), "%s/%s", dir, name);
        return conf_parser__new(initsys->path);
}

//==============================================================================
/**
 * @brief Function marks error of configuration. Errors of units of additional
 *        directories (e.g. SD card) do not start emergency shell (only check
 *        fails).
 */
//==============================================================================
static void config_error(initsys_t *initsys, unit_t *owner)
{
        if (not owner or initsys->check) {
                initsys->config_error = true;
        }
}

//==============================================================================
/**
 * @brief Function finds unit by file name or by name without type suffix (only
 *        when it is not ambiguous). Short name is searched first in main
 *        directory. Dependencies of unit of main directory are searched only in
 *        main directory (from: unit of dependency, NULL: request of user).
 */
//==============================================================================
static unit_t *find_unit(initsys_t *initsys, const char *name, const unit_t *from)
{
        unit_t *found[2] = {NULL, NULL}; // main directory, additional directories
        int matches[2] = {0, 0};
        size_t len = strlen(name);

        for (unit_t *unit = initsys->units; unit; unit = unit->next) {
                if (from and not from->owner and unit->owner) {
                        continue;
                }

                if (isstreq(unit->name, name)) {
                        return unit;
                }

                if (isstreqn(unit->name, name, len) and (unit->name[len] == '.') and
                        isstreq(&unit->name[len], TYPE_SUFFIX[unit->type])) {
                        int i = unit->owner ? 1 : 0;
                        found[i] = unit;
                        matches[i]++;
                }
        }

        if (matches[0]) {
                return (matches[0] == 1) ? found[0] : NULL;
        }

        return (matches[1] == 1) ? found[1] : NULL;
}

//==============================================================================
/**
 * @brief Function adds unit of selected file.
 */
//==============================================================================
static void load_unit(initsys_t *initsys, const char *dir, const char *name, unit_t *owner)
{
        const char *suffix = strrchr(name, '.');
        if (not suffix) {
                return;
        }

        unit_type_t type = UNIT_DRIVER;
        while (not isstreq(suffix, TYPE_SUFFIX[type])) {
                if (type == UNIT_SERVICE) {
                        return; // not a unit file
                }
                type++;
        }

        // units of main directory cannot be replaced
        for (unit_t *unit = initsys->units; unit; unit = unit->next) {
                if (isstreq(unit->name, name)) {
                        report("%s/%s: ignored, unit %s already exists", dir, name, name);
                        return;
                }
        }

        conf_parser_t *conf = open_unit_file(initsys, dir, name);
        if (not conf) {
                report("%s: cannot read unit file", name);
                config_error(initsys, owner);
                return;
        }

        unit_t *unit = calloc(1, sizeof(*unit));
        if (unit) {
                unit->owner = owner;
                unit->dir = dir;
                unit->type = type;
                unit->name = strdup(name);
                unit->wants = strdup(get(conf, "wants", ""));
                const char *description = get(conf, "description", NULL);
                unit->description = description ? strdup(description) : NULL;
                unit->enabled = conf_parser__is_value_true(get(conf, "enabled", "yes"));
                unit->required = conf_parser__is_value_true(get(conf, "required", "no"));
                unit->late = conf_parser__is_value_true(get(conf, "late", "no"));

                if (owner) {
                        // unit file is in file system of owner: implicit dependency
                        const char *after = get(conf, "after", "");
                        size_t len = strlen(owner->name) + strlen(after) + 2;
                        unit->after = malloc(len);
                        if (unit->after) {
                                snprintf(unit->after, len, "%s %s", owner->name, after);
                        }

                        if (unit->required) {
                                report("%s: key required is ignored in %s", name, dir);
                                unit->required = false;
                        }
                } else {
                        unit->after = strdup(get(conf, "after", ""));
                }

                unit->restart_delay = get_u32(conf, "restart_delay", RESTART_DELAY_MS);
                unit->restart_limit = get_u32(conf, "restart_limit", RESTART_LIMIT);
                unit->stop_timeout = get_u32(conf, "stop_timeout", STOP_TIMEOUT_MS);

                const char *restart = get(conf, "restart", "no");
                if (isstreq(restart, "always")) {
                        unit->restart = RESTART_ALWAYS;
                } else if (isstreq(restart, "on-failure")) {
                        unit->restart = RESTART_ON_FAILURE;
                } else if (not isstreq(restart, "no")) {
                        report("%s: unknown value restart=%s", name, restart);
                        config_error(initsys, owner);
                }
        }

        conf_parser__delete(conf);

        if (not unit or not unit->name or not unit->after or not unit->wants) {
                report("%s: not enough memory", name);
                config_error(initsys, owner);
                return;
        }

        // list is sorted by name: start order does not depend on file system
        unit_t **link = &initsys->units;
        while (*link and (strcmp((*link)->name, unit->name) < 0)) {
                link = &(*link)->next;
        }

        unit->next = *link;
        *link = unit;
        initsys->loaded++;
}

//==============================================================================
/**
 * @brief Function reads all unit files.
 */
//==============================================================================
static void load_units(initsys_t *initsys, const char *path, unit_t *owner)
{
        DIR *dir = opendir(path);
        if (not dir) {
                if (owner) {
                        // directory is optional (e.g. SD card without units)
                        if ((errno != ENOENT) or initsys->check) {
                                report("%s: %s, skipped", path, strerror(errno));
                        }
                } else {
                        report("%s: %s", path, strerror(errno));
                        initsys->config_error = true;
                }
                return;
        }

        struct dirent *entry;
        while ((entry = readdir(dir))) {
                load_unit(initsys, path, entry->d_name, owner);
        }

        closedir(dir);

        if (not owner and not initsys->units) {
                report("%s: no units", path);
                initsys->config_error = true;
        }
}

//==============================================================================
/**
 * @brief Function loads units of directory selected by key "units" of mount
 *        unit (path relative to mount point). Directory is loaded once.
 */
//==============================================================================
static void load_mount_units(initsys_t *initsys, unit_t *unit)
{
        unit->units_loaded = true;

        conf_parser_t *conf = open_unit_file(initsys, unit->dir, unit->name);
        if (not conf) {
                return;
        }

        const char *units = get(conf, "units", NULL);
        const char *target = get(conf, "target", NULL);

        if (units and target) {
                while (*units == '/') {
                        units++;
                }

                size_t len = strlen(target) + strlen(units) + 2;
                char *path = malloc(len);
                if (path) {
                        // path is used by units until reboot
                        snprintf(path, len, "%s%s%s", target, isstreq(target, "/") ? "" : "/", units);
                        u32_t loaded = initsys->loaded;
                        load_units(initsys, path, unit);
                        if (loaded == initsys->loaded) {
                                free(path);
                        }
                } else {
                        report("%s: not enough memory", unit->name);
                }
        }

        conf_parser__delete(conf);
}

//==============================================================================
/**
 * @brief Function initializes driver of unit.
 */
//==============================================================================
static bool start_driver(initsys_t *initsys, unit_t *unit, conf_parser_t *conf)
{
        UNUSED_ARG1(initsys);

        const char *module = get(conf, "module", NULL);
        const char *node = get(conf, "node", NULL);
        const char *mode = get(conf, "mode", NULL);

        if (not module) {
                report("%s: key module is required", unit->name);
                return false;
        }

        if (driver_init(module, get_u32(conf, "major", 0), get_u32(conf, "minor", 0), node,
                    get(conf, "config", NULL)) != 0) {
                report("%s: %s", unit->name, strerror(errno));
                return false;
        }

        if (node and mode and (chmod(node, strtoul(mode, NULL, 8)) != 0)) {
                report("%s: chmod: %s", unit->name, strerror(errno));
        }

        return true;
}

//==============================================================================
/**
 * @brief Function mounts file system of unit.
 */
//==============================================================================
static bool start_mount(initsys_t *initsys, unit_t *unit, conf_parser_t *conf)
{
        UNUSED_ARG1(initsys);

        const char *type = get(conf, "type", NULL);
        const char *target = get(conf, "target", NULL);

        if (not type or not target) {
                report("%s: keys type and target are required", unit->name);
                return false;
        }

        mkdir(target, 0777);

        if (mount(type, get(conf, "source", ""), target, get(conf, "options", "")) != 0) {
                report("%s: %s", unit->name, strerror(errno));
                return false;
        }

        return true;
}

//==============================================================================
/**
 * @brief Function starts process of service. Returns PID or 0 on error.
 */
//==============================================================================
static pid_t spawn_service(unit_t *unit, conf_parser_t *conf, const char *exec)
{
        const char *tty = get(conf, "tty", NULL);

        process_attr_t attr;
        memset(&attr, 0, sizeof(attr));
        attr.cwd = get(conf, "cwd", "/");
        attr.priority = PRIORITY_NORMAL;
        attr.detached = false;
        attr.fd_stdin = -1;
        attr.fd_stdout = tty ? -1 : fileno(stdout);
        attr.fd_stderr = tty ? -1 : fileno(stderr);
        attr.p_stdin = tty;
        attr.p_stdout = tty;
        attr.p_stderr = tty;

        pid_t pid;
        if (get(conf, "uid", NULL) or get(conf, "gid", NULL)) {
                pid = process_create_as(exec, &attr, get_u32(conf, "uid", 0), get_u32(conf, "gid", 0));
        } else {
                pid = process_create(exec, &attr);
        }

        if (pid == 0) {
                report("%s: %s: %s", unit->name, exec, strerror(errno));
        }

        return pid;
}

//==============================================================================
/**
 * @brief Function stops process of service: finish request and then kill.
 */
//==============================================================================
static void stop_process(unit_t *unit)
{
        if (unit->pid == 0) {
                return;
        }

        int status = 0;
        process_terminate(unit->pid);

        if (process_wait(unit->pid, &status, unit->stop_timeout) != 0) {
                process_kill(unit->pid);

                if (process_wait(unit->pid, &status, KILL_TIMEOUT_MS) != 0) {
                        report("%s: cannot stop process %d", unit->name, (int)unit->pid);
                }
        }

        unit->status = status;
        unit->pid = 0;
}

//==============================================================================
/**
 * @brief Function waits until service is ready: selected path exists.
 */
//==============================================================================
static bool wait_ready(initsys_t *initsys, unit_t *unit, const char *ready, u32_t timeout)
{
        UNUSED_ARG1(initsys);

        clock_t start = get_uptime_ms();

        while (true) {
                struct stat st;
                if (stat(ready, &st) == 0) {
                        return true;
                }

                if (process_wait(unit->pid, &unit->status, 0) == 0) {
                        unit->pid = 0;
                        report("%s: finished before ready (status %d)", unit->name, unit->status);
                        return false;
                }

                if ((get_uptime_ms() - start) >= timeout) {
                        report("%s: not ready in %u ms", unit->name, (unsigned)timeout);
                        stop_process(unit);
                        return false;
                }

                msleep(READY_POLL_MS);
        }
}

//==============================================================================
/**
 * @brief Function starts service of unit.
 */
//==============================================================================
static bool start_service(initsys_t *initsys, unit_t *unit, conf_parser_t *conf)
{
        const char *exec = get(conf, "exec", NULL);
        const char *ready = get(conf, "ready", NULL);
        bool oneshot = isstreq(get(conf, "type", "simple"), "oneshot");

        if (not exec) {
                report("%s: key exec is required", unit->name);
                return false;
        }

        // file of previous instance would report readiness too early
        struct stat st;
        if (ready and (stat(ready, &st) == 0) and (S_ISREG(st.st_mode) or S_ISSOCK(st.st_mode))) {
                remove(ready);
        }

        unit->pid = spawn_service(unit, conf, exec);
        if (unit->pid == 0) {
                return false;
        }

        if (oneshot) {
                // timeout 0: no limit (e.g. password typed by user)
                u32_t timeout = get_u32(conf, "timeout", ONESHOT_TIMEOUT_MS);
                if (timeout == 0) {
                        timeout = MAX_DELAY_MS;
                }

                if (process_wait(unit->pid, &unit->status, timeout) != 0) {
                        report("%s: timeout", unit->name);
                        stop_process(unit);
                        return false;
                }

                unit->pid = 0;

                if (unit->status != 0) {
                        report("%s: failed (status %d)", unit->name, unit->status);
                        return false;
                }

                return true;
        }

        return ready ? wait_ready(initsys, unit, ready, get_u32(conf, "ready_timeout", READY_TIMEOUT_MS)) : true;
}

//==============================================================================
/**
 * @brief Function executes command of key "condition_exec". Unit is started
 *        when command finishes with status 0.
 *
 * @return 1: condition met (or no condition), 0: not met, -1: error
 */
//==============================================================================
static int check_condition(unit_t *unit, conf_parser_t *conf)
{
        const char *cmd = get(conf, "condition_exec", NULL);
        if (not cmd) {
                return 1;
        }

        process_attr_t attr;
        memset(&attr, 0, sizeof(attr));
        attr.cwd = "/";
        attr.priority = PRIORITY_NORMAL;
        attr.detached = false;
        attr.fd_stdin = -1;
        attr.fd_stdout = fileno(stdout);
        attr.fd_stderr = fileno(stderr);

        pid_t pid = process_create(cmd, &attr);
        if (pid == 0) {
                report("%s: condition %s: %s", unit->name, cmd, strerror(errno));
                return -1;
        }

        int status = 0;
        if (process_wait(pid, &status, CONDITION_TIMEOUT_MS) != 0) {
                process_kill(pid);
                process_wait(pid, &status, KILL_TIMEOUT_MS);
                report("%s: condition timeout", unit->name);
                return -1;
        }

        if (status != 0) {
                report("%s: condition not met, skipped", unit->name);
                return 0;
        }

        return 1;
}

//==============================================================================
/**
 * @brief Function starts units listed in "after" or "wants" key.
 */
//==============================================================================
static bool start_dependencies(initsys_t *initsys, unit_t *unit, const char *list, bool required, bool *skipped)
{
        char name[64];

        while (next_word(&list, name, sizeof(name))) {
                unit_t *dep = find_unit(initsys, name, unit);

                if (not dep) {
                        if (required) {
                                report("%s: unknown or ambiguous unit '%s'", unit->name, name);
                                config_error(initsys, unit->owner);
                                return false;
                        }

                } else if (dep->state == STATE_STARTING) {
                        report("%s: dependency cycle with %s", unit->name, dep->name);
                        config_error(initsys, unit->owner);
                        return false;

                } else if ((dep->state == STATE_SKIPPED) and not initsys->request) {
                        // condition is checked again only by request of user (start)
                        if (required) {
                                *skipped = true;
                                return false;
                        }

                } else if ((dep->state != STATE_ACTIVE) and
                        (required or (dep->enabled and (dep->state != STATE_FAILED) and
                                      ((dep->state != STATE_SKIPPED) or initsys->request)))) {
                        if (not start_unit(initsys, dep) and required) {
                                if (dep->state == STATE_SKIPPED) {
                                        *skipped = true;
                                } else {
                                        report("%s: required unit %s is not active", unit->name, dep->name);
                                }
                                return false;
                        }
                }
        }

        return true;
}

//==============================================================================
/**
 * @brief Function starts unit and its dependencies (sequentially).
 */
//==============================================================================
static bool start_unit(initsys_t *initsys, unit_t *unit)
{
        if (unit->state == STATE_ACTIVE) {
                return true;
        }

        unit->state = STATE_STARTING;

        bool skipped = false;
        bool ok = start_dependencies(initsys, unit, unit->after, true, &skipped) and
                start_dependencies(initsys, unit, unit->wants, false, &skipped);

        if (ok) {
                conf_parser_t *conf = open_unit_file(initsys, unit->dir, unit->name);
                if (not conf) {
                        report("%s: cannot read unit file", unit->name);
                        config_error(initsys, unit->owner);
                        ok = false;

                } else if (initsys->check) {
                        // condition is not executed: check has no side effects
                        const char *cmd = get(conf, "condition_exec", NULL);
                        if (cmd) {
                                report("start %s (condition: %s)", unit->name, cmd);
                        } else {
                                report("start %s", unit->name);
                        }
                        conf_parser__delete(conf);

                } else {
                        int cond = check_condition(unit, conf);
                        if (cond <= 0) {
                                skipped = (cond == 0);
                                ok = false;

                        } else {
                                switch (unit->type) {
                                case UNIT_DRIVER:
                                        ok = start_driver(initsys, unit, conf);
                                        break;
                                case UNIT_MOUNT:
                                        ok = start_mount(initsys, unit, conf);
                                        break;
                                default:
                                        ok = start_service(initsys, unit, conf);
                                        break;
                                }
                        }

                        conf_parser__delete(conf);
                }
        }

        if (initsys->booting and not initsys->quiet and not initsys->check) {
                report_result(unit->name, unit->description, skipped ? STATE_SKIPPED : ok ? STATE_ACTIVE : STATE_FAILED);
        }

        if (skipped) {
                unit->state = STATE_SKIPPED;
                return false;
        }

        if (ok) {
                unit->state = STATE_ACTIVE;
                unit->seq = ++initsys->seq;

                if ((unit->type == UNIT_MOUNT) and not unit->units_loaded) {
                        load_mount_units(initsys, unit);
                }
        } else {
                unit->state = STATE_FAILED;
                initsys->emergency |= unit->required;
        }

        return ok;
}

//==============================================================================
/**
 * @brief Function checks if unit requires selected unit.
 */
//==============================================================================
static bool is_required_by(initsys_t *initsys, unit_t *unit, unit_t *by)
{
        const char *list = by->after;
        char name[64];

        while (next_word(&list, name, sizeof(name))) {
                if (find_unit(initsys, name, by) == unit) {
                        return true;
                }
        }

        return false;
}

//==============================================================================
/**
 * @brief Function stops units that require selected unit and then the unit.
 *        Drivers stay initialized.
 */
//==============================================================================
static bool stop_unit(initsys_t *initsys, unit_t *unit)
{
        if ((unit->state != STATE_ACTIVE) and (unit->state != STATE_RESTARTING)) {
                unit->state = STATE_INACTIVE;
                return true;
        }

        if (unit->type == UNIT_DRIVER) {
                return false;
        }

        for (unit_t *other = initsys->units; other; other = other->next) {
                if ((other->state == STATE_ACTIVE or other->state == STATE_RESTARTING) and
                        (other->type != UNIT_DRIVER) and is_required_by(initsys, unit, other)) {
                        other->was_active = true;
                        if (not stop_unit(initsys, other)) {
                                return false;
                        }
                }
        }

        if (unit->type == UNIT_SERVICE) {
                stop_process(unit);

        } else {
                conf_parser_t *conf = open_unit_file(initsys, unit->dir, unit->name);
                const char *target = conf ? get(conf, "target", NULL) : NULL;
                bool ok = target and (umount(target) == 0);
                if (not ok) {
                        report("%s: umount: %s", unit->name, strerror(errno));
                }
                conf_parser__delete(conf);

                if (not ok) {
                        return false;
                }
        }

        unit->state = STATE_INACTIVE;

        return true;
}

//==============================================================================
/**
 * @brief Function starts enabled units which were never started, also units
 *        loaded by started mount units.
 */
//==============================================================================
static void start_new_units(initsys_t *initsys)
{
        // pass 0: units without key "late", pass 1: also late units (e.g. shells);
        // a late unit required by other unit is started earlier by dependency
        for (int pass = 0; pass < 2; pass++) {
                u32_t loaded;

                do {
                        loaded = initsys->loaded;

                        for (unit_t *unit = initsys->units; unit; unit = unit->next) {
                                if (unit->enabled and (unit->state == STATE_INACTIVE) and (unit->seq == 0) and
                                    (pass or not unit->late)) {
                                        start_unit(initsys, unit);
                                }
                        }
                } while (loaded != initsys->loaded);
        }
}

//==============================================================================
/**
 * @brief Function handles end of service process: restart policy.
 */
//==============================================================================
static void service_exited(initsys_t *initsys, unit_t *unit, int status)
{
        UNUSED_ARG1(initsys);

        bool failed = status != 0;

        unit->pid = 0;
        unit->status = status;

        if (failed) {
                report("%s: finished with status %d", unit->name, status);
        }

        if ((unit->restart == RESTART_NO) or ((unit->restart == RESTART_ON_FAILURE) and not failed)) {
                unit->state = failed ? STATE_FAILED : STATE_INACTIVE;
                return;
        }

        clock_t now = get_uptime_ms();

        if ((unit->restarts == 0) or ((now - unit->window_start) > RESTART_WINDOW_MS)) {
                unit->window_start = now;
                unit->restarts = 0;
        }

        // limit 0: not limited
        if (unit->restart_limit and (unit->restarts >= unit->restart_limit)) {
                report("%s: restarted too many times, given up", unit->name);
                unit->state = STATE_FAILED;
                return;
        }

        // delay is doubled at each next restart
        u32_t delay = unit->restart_delay << min(unit->restarts, 5);
        unit->next_start = now + min(delay, max(unit->restart_delay, RESTART_DELAY_MAX_MS));
        unit->restarts++;
        unit->state = STATE_RESTARTING;
}

//==============================================================================
/**
 * @brief Function releases finished processes and starts services again.
 */
//==============================================================================
static void supervise(initsys_t *initsys)
{
        int status = 0;
        pid_t pid;

        while ((pid = process_wait_child(&status, 0)) != 0) {
                for (unit_t *unit = initsys->units; unit; unit = unit->next) {
                        if (unit->pid == pid) {
                                service_exited(initsys, unit, status);
                                break;
                        }
                }
        }

        clock_t now = get_uptime_ms();

        for (unit_t *unit = initsys->units; unit; unit = unit->next) {
                if ((unit->state == STATE_RESTARTING) and (now >= unit->next_start)) {
                        report("%s: restart", unit->name);

                        unit->state = STATE_INACTIVE;
                        if (not start_unit(initsys, unit) and (unit->state != STATE_SKIPPED)) {
                                service_exited(initsys, unit, EXIT_FAILURE);
                        }
                }
        }
}

//==============================================================================
/**
 * @brief Function sends text to client.
 */
//==============================================================================
static void reply(initsys_t *initsys, const char *fmt, ...)
{
        va_list args;
        va_start(args, fmt);
        vsnprintf(initsys->line, sizeof(initsys->line), fmt, args);
        va_end(args);

        socket_write(initsys->client, initsys->line, strlen(initsys->line));
}

//==============================================================================
/**
 * @brief Function sends state of unit.
 */
//==============================================================================
static void reply_status(initsys_t *initsys, unit_t *unit)
{
        char pid[12] = "-";
        if (unit->pid) {
                snprintf(pid, sizeof(pid), "%d", (int)unit->pid);
        }

        if (unit->description) {
                reply(initsys, "%-24s %-10s pid %-4s restarts %-3u %s\n", unit->name, STATE_NAME[unit->state],
                        pid, (unsigned)unit->restarts, unit->description);
        } else {
                reply(initsys, "%-24s %-10s pid %-4s restarts %u\n", unit->name, STATE_NAME[unit->state], pid,
                        (unsigned)unit->restarts);
        }
}

//==============================================================================
/**
 * @brief Function sends result of start request.
 */
//==============================================================================
static void reply_start(initsys_t *initsys, unit_t *unit, bool ok)
{
        if (ok) {
                reply(initsys, INITSYS_REPLY_OK "\n");
        } else if (unit->state == STATE_SKIPPED) {
                reply(initsys, "ERR %s is skipped (condition not met)\n", unit->name);
        } else {
                reply(initsys, "ERR start failed\n");
        }
}

//==============================================================================
/**
 * @brief Function executes request of client.
 */
//==============================================================================
static void execute(initsys_t *initsys, const char *command, const char *name, bool is_root)
{
        unit_t *unit = isstrempty(name) ? NULL : find_unit(initsys, name, NULL);

        if (not isstrempty(name) and not unit) {
                reply(initsys, "ERR unknown unit %s\n", name);

        } else if (isstreq(command, "status") or isstreq(command, "list")) {
                if (unit) {
                        reply_status(initsys, unit);
                } else {
                        for (unit = initsys->units; unit; unit = unit->next) {
                                reply_status(initsys, unit);
                        }
                }
                reply(initsys, INITSYS_REPLY_OK "\n");

        } else if (not is_root) {
                reply(initsys, "ERR permission denied\n");

        } else if (isstreq(command, "reboot") or isstreq(command, "poweroff")) {
                initsys->halt = true;
                initsys->poweroff = isstreq(command, "poweroff");
                reply(initsys, INITSYS_REPLY_OK "\n");

        } else if (not unit) {
                reply(initsys, "ERR unit name is required\n");

        } else if (isstreq(command, "start")) {
                unit->restarts = 0;
                initsys->request = true;
                bool ok = start_unit(initsys, unit);
                initsys->request = false;
                start_new_units(initsys); // units of mount which was not started at boot
                reply_start(initsys, unit, ok);

        } else if (isstreq(command, "stop")) {
                reply(initsys, stop_unit(initsys, unit) ? INITSYS_REPLY_OK "\n" : "ERR unit cannot be stopped\n");

        } else if (isstreq(command, "restart")) {
                for (unit_t *other = initsys->units; other; other = other->next) {
                        other->was_active = false;
                }

                if (not stop_unit(initsys, unit)) {
                        reply(initsys, "ERR unit cannot be stopped\n");
                        return;
                }

                unit->restarts = 0;
                initsys->request = true;
                bool ok = start_unit(initsys, unit);
                initsys->request = false;

                // units stopped because they require restarted unit
                for (unit_t *other = initsys->units; other; other = other->next) {
                        if (other->was_active) {
                                ok &= start_unit(initsys, other);
                        }
                }

                reply_start(initsys, unit, ok);

        } else {
                reply(initsys, "ERR unknown command %s\n", command);
        }
}

//==============================================================================
/**
 * @brief Function waits for client request (it is also the delay of main loop).
 */
//==============================================================================
static void serve(initsys_t *initsys)
{
        if (not initsys->server) {
                msleep(POLL_PERIOD_MS);
                return;
        }

        if (socket_accept(initsys->server, &initsys->client) != 0) {
                return;
        }

        socket_set_recv_timeout(initsys->client, REQUEST_TIMEOUT_MS);
        socket_set_send_timeout(initsys->client, REQUEST_TIMEOUT_MS);

        char request[80];
        size_t len = 0;
        char c = '\0';

        while ((len < sizeof(request) - 1) and (socket_read(initsys->client, &c, 1) == 1) and (c != '\n')) {
                request[len++] = c;
        }

        request[len] = '\0';

        if (c == '\n') {
                char *name = strchr(request, ' ');
                if (name) {
                        *name++ = '\0';
                        name[strcspn(name, " ")] = '\0';
                }

                NET_credentials_t cred;
                bool is_root = (socket_get_peer_credentials(initsys->client, &cred) == 0) and (cred.uid == 0);

                execute(initsys, request, name ? name : "", is_root);
        }

        socket_close(initsys->client);
        initsys->client = NULL;
}

//==============================================================================
/**
 * @brief Function creates control socket.
 */
//==============================================================================
static void open_control_socket(initsys_t *initsys)
{
        // network of local sockets (already added when error)
        ifadd(INITSYS_NETWORK, NET_FAMILY__UNIX, NULL);
        ifup(INITSYS_NETWORK, NULL, 0);

        initsys->server = socket_open(INITSYS_NETWORK, NET_SOCKET_TYPE__STREAM, 0);
        if (initsys->server) {
                NET_UDS_sockaddr_t addr;
                memset(&addr, 0, sizeof(addr));
                strncpy(addr.path, INITSYS_SOCKET_PATH, sizeof(addr.path) - 1);

                remove(INITSYS_SOCKET_PATH);

                if ((socket_bind(initsys->server, (const NET_generic_sockaddr_t *)&addr, sizeof(addr)) == 0) and
                        (socket_listen(initsys->server) == 0)) {

                        // state can be read by all users, other requests only by root
                        chmod(INITSYS_SOCKET_PATH, 0666);
                        socket_set_recv_timeout(initsys->server, POLL_PERIOD_MS);
                        return;
                }

                socket_close(initsys->server);
                initsys->server = NULL;
        }

        report("control socket: %s", strerror(errno));
}

//==============================================================================
/**
 * @brief Function returns number of processes which should be finished before
 *        unmount. Selected action is called for each of them.
 */
//==============================================================================
static size_t for_each_other_process(int (*action)(pid_t))
{
        pid_t pids[MAX_PROCESSES];
        size_t count = 0;
        pid_t self = process_getpid();

        char name[16];
        process_stat_t stat;
        memset(&stat, 0, sizeof(stat));
        stat.cmdline_buf = name;
        stat.cmdline_len = sizeof(name);

        // list is collected first: action can change the list
        for (size_t i = 0; (count < MAX_PROCESSES) and (process_stat_seek(i, &stat) == 0); i++) {
                if ((stat.pid != self) and not isstreqn(name, "kworker", 7)) {
                        pids[count++] = stat.pid;
                }
        }

        for (size_t i = 0; action and (i < count); i++) {
                action(pids[i]);
        }

        return count;
}

//==============================================================================
/**
 * @brief Function finishes all other processes.
 */
//==============================================================================
static void finish_processes(void)
{
        for_each_other_process(process_terminate);

        for (u32_t t = 0; (t < TERMINATE_ALL_MS) and for_each_other_process(NULL); t += READY_POLL_MS) {
                msleep(READY_POLL_MS);
        }

        for_each_other_process(process_kill);

        for (u32_t t = 0; (t < KILL_TIMEOUT_MS) and for_each_other_process(NULL); t += READY_POLL_MS) {
                while (process_wait_child(NULL, 0) != 0) {
                        ;
                }
                msleep(READY_POLL_MS);
        }
}

//==============================================================================
/**
 * @brief Function unmounts all file systems except root, nested file systems first.
 */
//==============================================================================
static void unmount_all(initsys_t *initsys)
{
        char **dirs = calloc(MAX_MOUNTS, sizeof(*dirs));
        if (not dirs) {
                return;
        }

        size_t count = 0;

        for (size_t i = 0; count < MAX_MOUNTS; i++) {
                struct mntent mnt;
                memset(&mnt, 0, sizeof(mnt));
                errno = 0;

                if ((getmntentry(i, &mnt) != 0) and
                        ((errno == ENOENT) or (errno == ENOSYS) or not mnt.mnt_dir)) {
                        break;
                }

                if (not isstreq(mnt.mnt_dir, "/")) {
                        dirs[count] = strdup(mnt.mnt_dir);
                        count += dirs[count] ? 1 : 0;
                }
        }

        // mount list not available: only file systems of units are known
        if (count == 0) {
                for (unit_t *unit = initsys->units; unit and (count < MAX_MOUNTS); unit = unit->next) {
                        if ((unit->type == UNIT_MOUNT) and (unit->state == STATE_ACTIVE)) {
                                stop_unit(initsys, unit);
                        }
                }
        }

        // unmounted file system can release other one, e.g. image file on disk
        bool progress = true;
        while (progress) {
                progress = false;

                for (size_t i = count; i-- > 0;) {
                        if (dirs[i] and (umount(dirs[i]) == 0)) {
                                free(dirs[i]);
                                dirs[i] = NULL;
                                progress = true;
                        }
                }
        }

        for (size_t i = 0; i < count; i++) {
                if (dirs[i]) {
                        umount(dirs[i]);
                        report("%s: not unmounted: %s", dirs[i], strerror(errno));
                        free(dirs[i]);
                }
        }

        free(dirs);
}

//==============================================================================
/**
 * @brief Function stops the system and restarts or powers off.
 */
//==============================================================================
static void halt_system(initsys_t *initsys)
{
        report("system is going to %s", initsys->poweroff ? "power off" : "reboot");

        socket_close(initsys->server);
        initsys->server = NULL;
        remove(INITSYS_SOCKET_PATH);

        // services are stopped in reverse order of start
        while (true) {
                unit_t *last = NULL;

                for (unit_t *unit = initsys->units; unit; unit = unit->next) {
                        if (unit->type == UNIT_SERVICE) {
                                if (unit->state == STATE_RESTARTING) {
                                        unit->state = STATE_INACTIVE;
                                } else if (unit->pid and (not last or (unit->seq > last->seq))) {
                                        last = unit;
                                }
                        }
                }

                if (not last) {
                        break;
                }

                report("stop %s", last->name);
                stop_process(last);
                last->state = STATE_INACTIVE;
        }

        finish_processes();

        sync();
        unmount_all(initsys);
        sync();

        report("%s", initsys->poweroff ? "power off" : "reboot");
        fflush(stdout);
        msleep(100);

        if (initsys->poweroff) {
                system_shutdown();
        } else {
                system_reboot();
        }

        report("system call failed: %s", strerror(errno));
}

//==============================================================================
/**
 * @brief Function prints kernel panic or application crash of previous run
 *        of the system (information is cleared by reading).
 */
//==============================================================================
static void show_kernel_panic_info(void)
{
        kernel_panic_info_t info;
        if (not get_kernel_panic_info(&info)) {
                return;
        }

        fputs("" VT100_FONT_COLOR_RED, stdout);
        printf("*** %s ***\n", (info.flags & KERNEL_PANIC_FLAG__KERNEL_PANIC) ? "KERNEL PANIC" : "APP CRASH");
        printf("  Cause  : %s (%d)\n", info.cause_str, info.cause);
        printf("  PID    : %u (%.*s)\n", (unsigned)info.pid, (int)sizeof(info.name), info.name);
        printf("  TID    : %u\n", (unsigned)info.tid);
        printf("  SPACE  : %s\n", (info.flags & KERNEL_PANIC_FLAG__KERNEL_SPACE) ? "kernel" : "user");
        printf("  SYSCALL: %u\n", (unsigned)info.syscall);
        printf("  FLAGS  : %s%s%s\n", (info.flags & KERNEL_PANIC_FLAG__KERNEL_SPACE) ? "KS:1 " : "KS:0 ",
                (info.flags & KERNEL_PANIC_FLAG__KERNEL_PANIC) ? "KP:1 " : "KP:0 ",
                (info.flags & KERNEL_PANIC_FLAG__PANIC_LOOP) ? "PL:1 " : "PL:0 ");
        printf("  CORE   : %u\n", (unsigned)info.core);
        printf(VT100_RESET_ATTRIBUTES "\n");

        // message is visible before boot messages scroll it out
        sleep(PANIC_INFO_DELAY_S);
}

//==============================================================================
/**
 * @brief Function starts shell on console of the manager.
 */
//==============================================================================
static void start_emergency_shell(void)
{
        if (not stdin) {
                return; // no console
        }

        report("errors at boot, starting emergency shell");

        process_attr_t attr;
        memset(&attr, 0, sizeof(attr));
        attr.cwd = "/";
        attr.priority = PRIORITY_NORMAL;
        attr.detached = true;
        attr.fd_stdin = fileno(stdin);
        attr.fd_stdout = fileno(stdout);
        attr.fd_stderr = fileno(stderr);

        if (process_create(EMERGENCY_SHELL, &attr) == 0) {
                report("%s: %s", EMERGENCY_SHELL, strerror(errno));
        }
}

//==============================================================================
/**
 * @brief Service manager: starts units and supervises services.
 */
//==============================================================================
int initsys_run(int argc, char *argv[])
{
        initsys_t *initsys = calloc(1, sizeof(*initsys));
        if (not initsys) {
                perror("initsys");
                return EXIT_FAILURE;
        }

        initsys->dir = UNITS_DIR;

        for (int i = 1; i < argc; i++) {
                if (isstreq(argv[i], "--check")) {
                        initsys->check = true;
                } else if ((isstreq(argv[i], "-d") or isstreq(argv[i], "--units")) and (i + 1 < argc)) {
                        initsys->dir = argv[++i];
                } else if (isstreq(argv[i], "-q") or isstreq(argv[i], "--quiet")) {
                        initsys->quiet = true;
                } else {
                        printf("Usage: %s [-d|--units <units directory>] [-q|--quiet] [--check]\n", argv[0]);
                        free(initsys);
                        return EXIT_FAILURE;
                }
        }

        if (not initsys->check and not initsys->quiet) {
                printf("\n" VT100_FONT_BOLD "Welcome to %s %s!" VT100_RESET_ATTRIBUTES "\n\n", get_OS_name(),
                        get_OS_version());
        }

        // errors are printed also in quiet mode; without console information is
        // not read (it is cleared by reading)
        if (not initsys->check and stdout) {
                show_kernel_panic_info();
        }

        load_units(initsys, initsys->dir, NULL);

        // opened before units are started: requests (e.g. reboot) wait for end of boot
        if (not initsys->check) {
                open_control_socket(initsys);
        }

        initsys->booting = true;
        start_new_units(initsys);
        initsys->booting = false;

        if (initsys->check) {
                report("check %s", initsys->config_error ? "failed" : "passed");
                return initsys->config_error ? EXIT_FAILURE : EXIT_SUCCESS;
        }

        if (initsys->config_error or initsys->emergency) {
                start_emergency_shell();
        }

        while (true) {
                serve(initsys);
                supervise(initsys);

                if (initsys->halt) {
                        halt_system(initsys);
                        initsys->halt = false;
                        open_control_socket(initsys);
                }
        }
}

/*==============================================================================
  End of file
==============================================================================*/
