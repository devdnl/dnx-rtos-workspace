/*==============================================================================
File    find.c

Author  Daniel Zorychta

Brief   Search for files in a directory hierarchy.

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

        Expression: tests -name, -iname, -path, -type, -size, -mtime, -mmin,
        -newer, -empty; actions -print, -delete, -exec CMD {} ';'; operators
        '!' (-not), -a (-and, implicit), -o (-or), '(' ')'; options -maxdepth,
        -mindepth, -depth. Without an action the matching files are printed.

==============================================================================*/

/*==============================================================================
  Include files
==============================================================================*/
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>
#include <dnx/misc.h>
#include <dnx/os.h>
#include <dnx/thread.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define MAX_DEPTH_LIMIT 64
#define EXEC_TIMEOUT    MAX_DELAY_MS
#define CWD_LEN         256

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
typedef enum {
        NODE_AND,
        NODE_OR,
        NODE_NOT,
        NODE_TRUE,
        NODE_NAME,
        NODE_INAME,
        NODE_PATH,
        NODE_TYPE,
        NODE_SIZE,
        NODE_MTIME,
        NODE_MMIN,
        NODE_NEWER,
        NODE_EMPTY,
        NODE_PRINT,
        NODE_DELETE,
        NODE_EXEC,
} node_type_t;

typedef struct node {
        node_type_t type;
        struct node *left;
        struct node *right;
        const char *str; // pattern, file type
        char **argv;     // -exec arguments (NULL terminated)
        int cmp;         // -1: less, 0: equal, 1: greater
        i64_t num;       // size (bytes), time (s, min), unit of size
        i64_t unit;      // size unit
} node_t;

typedef struct {
        const char *path;
        const char *name;
        struct stat st;
} file_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/
static node_t *parse_or(void);

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        char **argv;
        int argc;
        int pos;
        node_t *root;
        bool has_action;
        bool depth_first;
        int maxdepth;
        int mindepth;
        time_t now;
        bool errors;
        bool parse_error;
        char cwd[CWD_LEN];
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(find, STACK_DEPTH_MEDIUM);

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
        printf("Usage: %s [PATH...] [EXPRESSION]\n", name);
        printf("Options:   -maxdepth N, -mindepth N, -depth (content before directory)\n");
        printf("Tests:     -name PATTERN, -iname PATTERN, -path PATTERN, -type f|d|c|b|p|s,\n");
        printf("           -size [+-]N[c|k|M|G] (no unit: 512 B blocks), -mtime [+-]DAYS,\n");
        printf("           -mmin [+-]MINUTES, -newer FILE, -empty\n");
        printf("Actions:   -print, -delete, -exec COMMAND {} ';'\n");
        printf("Operators: ( EXPR ), ! EXPR, -not EXPR, EXPR -a EXPR, EXPR -o EXPR\n");
        printf("Patterns: '*', '?' and [...] (quote them in shell).\n");
}

//==============================================================================
/**
 * @brief  Print error message.
 *
 * @param  path         file path
 * @param  msg          message
 */
//==============================================================================
static void error(const char *path, const char *msg)
{
        global->errors = true;
        fprintf(stderr, "find: %s: %s\n", path, msg);
}

//==============================================================================
/**
 * @brief  Match string with shell pattern (*, ?, [...], [!...], \).
 *
 * @param  pat          pattern
 * @param  str          string
 * @param  icase        ignore case
 * @param  slash        '*' and '?' match '/' (-path)
 *
 * @return true if matched.
 */
//==============================================================================
static bool match(const char *pat, const char *str, bool icase, bool slash)
{
        const char *star_pat = NULL;
        const char *star_str = NULL;

        while (*str) {
                bool ok = false;
                const char *next = pat + 1;

                if (*pat == '*') {
                        star_pat = ++pat;
                        star_str = str;
                        continue;

                } else if ((*pat == '?') and (slash or (*str != '/'))) {
                        ok = true;

                } else if (*pat == '[') {
                        const char *p = pat + 1;
                        bool neg = (*p == '!') or (*p == '^');
                        if (neg) {
                                p++;
                        }

                        bool in = false;
                        const char *start = p;
                        while (*p and ((*p != ']') or (p == start))) {
                                char lo = *p;
                                char hi = lo;
                                if ((p[1] == '-') and p[2] and (p[2] != ']')) {
                                        hi = p[2];
                                        p += 2;
                                }
                                char c = *str;
                                if (icase) {
                                        c = tolower((unsigned char)c);
                                        lo = tolower((unsigned char)lo);
                                        hi = tolower((unsigned char)hi);
                                }
                                if ((c >= lo) and (c <= hi)) {
                                        in = true;
                                }
                                p++;
                        }

                        if (*p == ']') {
                                ok = (in != neg) and (slash or (*str != '/'));
                                next = p + 1;
                        } else {
                                // not closed: '[' is an ordinary character
                                ok = (*str == '[');
                        }

                } else {
                        char pc = *pat;
                        if ((pc == '\\') and pat[1]) {
                                pc = pat[1];
                                next = pat + 2;
                        }
                        if (icase) {
                                ok = (pc != '\0') and
                                        (tolower((unsigned char)pc) == tolower((unsigned char)*str));
                        } else {
                                ok = (pc != '\0') and (pc == *str);
                        }
                }

                if (ok) {
                        pat = next;
                        str++;

                } else if (star_pat and (slash or (*star_str != '/'))) {
                        // '*' takes one more character
                        pat = star_pat;
                        str = ++star_str;

                } else {
                        return false;
                }
        }

        while (*pat == '*') {
                pat++;
        }

        return (*pat == '\0');
}

//==============================================================================
/**
 * @brief  Allocate expression node.
 *
 * @param  type         node type
 * @param  left         left operand
 * @param  right        right operand
 *
 * @return Node or NULL on error.
 */
//==============================================================================
static node_t *node_new(node_type_t type, node_t *left, node_t *right)
{
        node_t *n = calloc(1, sizeof(node_t));
        if (n) {
                n->type = type;
                n->left = left;
                n->right = right;
        } else {
                global->parse_error = true;
                fprintf(stderr, "find: %s\n", strerror(ENOMEM));
        }
        return n;
}

//==============================================================================
/**
 * @brief  Free expression tree.
 *
 * @param  n            node
 */
//==============================================================================
static void node_free(node_t *n)
{
        if (n) {
                node_free(n->left);
                node_free(n->right);
                free(n->argv);
                free(n);
        }
}

//==============================================================================
/**
 * @brief  Next argument of expression.
 *
 * @param  opt          option which needs the argument
 *
 * @return Argument or NULL (error reported).
 */
//==============================================================================
static const char *next_arg(const char *opt)
{
        if (global->pos >= global->argc) {
                fprintf(stderr, "find: missing argument to '%s'\n", opt);
                global->parse_error = true;
                return NULL;
        }

        return global->argv[global->pos++];
}

//==============================================================================
/**
 * @brief  Parse number with optional sign (+N greater, -N less, N equal).
 *
 * @param  opt          option
 * @param  str          number
 * @param  n            node (cmp and num are set)
 * @param  unit         unit character (NULL: no unit allowed)
 *
 * @return true on success.
 */
//==============================================================================
static bool parse_number(const char *opt, const char *str, node_t *n, char *unit)
{
        const char *p = str;
        n->cmp = (*p == '+') ? 1 : (*p == '-') ? -1 : 0;
        if (n->cmp) {
                p++;
        }

        if (not isdigit((unsigned char)*p)) {
                goto fail;
        }

        n->num = 0;
        while (isdigit((unsigned char)*p)) {
                n->num = n->num * 10 + (*p++ - '0');
        }

        if (unit and *p and (p[1] == '\0')) {
                *unit = *p++;
        }

        if (*p == '\0') {
                return true;
        }

fail:
        fprintf(stderr, "find: invalid argument '%s' to '%s'\n", str, opt);
        global->parse_error = true;
        return false;
}

//==============================================================================
/**
 * @brief  Parse primary expression (test, action, option, parentheses, '!').
 *
 * @return Node or NULL on error or end of expression.
 */
//==============================================================================
static node_t *parse_primary(void)
{
        if (global->parse_error or (global->pos >= global->argc)) {
                return NULL;
        }

        const char *arg = global->argv[global->pos++];

        if (isstreq(arg, "!") or isstreq(arg, "-not")) {
                node_t *operand = parse_primary();
                if (operand == NULL) {
                        if (not global->parse_error) {
                                fprintf(stderr, "find: expected an expression after '%s'\n", arg);
                                global->parse_error = true;
                        }
                        return NULL;
                }
                return node_new(NODE_NOT, operand, NULL);

        } else if (isstreq(arg, "(")) {
                node_t *expr = parse_or();
                if (global->parse_error) {
                        node_free(expr);
                        return NULL;
                }
                if ((expr == NULL) or (global->pos >= global->argc) or
                        not isstreq(global->argv[global->pos], ")")) {
                        fprintf(stderr, "find: invalid expression; expected ')'\n");
                        global->parse_error = true;
                        node_free(expr);
                        return NULL;
                }
                global->pos++;
                return expr;
        }

        node_t *n = NULL;
        const char *val = NULL;

        if (isstreq(arg, "-name") or isstreq(arg, "-iname") or isstreq(arg, "-path")) {
                if ((val = next_arg(arg))) {
                        n = node_new(isstreq(arg, "-name")       ? NODE_NAME
                                        : isstreq(arg, "-iname") ? NODE_INAME
                                                                 : NODE_PATH,
                                NULL, NULL);
                        if (n) {
                                n->str = val;
                        }
                }

        } else if (isstreq(arg, "-type")) {
                if ((val = next_arg(arg))) {
                        if ((strlen(val) != 1) or not strchr("fdcbps", val[0])) {
                                fprintf(stderr, "find: unknown argument to -type: %s\n", val);
                                global->parse_error = true;
                        } else if ((n = node_new(NODE_TYPE, NULL, NULL))) {
                                n->str = val;
                        }
                }

        } else if (isstreq(arg, "-size")) {
                if ((val = next_arg(arg)) and (n = node_new(NODE_SIZE, NULL, NULL))) {
                        char unit = 'b';
                        if (parse_number(arg, val, n, &unit)) {
                                switch (unit) {
                                case 'b':
                                        n->unit = 512;
                                        break;
                                case 'c':
                                        n->unit = 1;
                                        break;
                                case 'k':
                                        n->unit = 1024;
                                        break;
                                case 'M':
                                        n->unit = 1024 * 1024;
                                        break;
                                case 'G':
                                        n->unit = 1024 * 1024 * 1024;
                                        break;
                                default:
                                        fprintf(stderr, "find: invalid unit '%c' of -size\n", unit);
                                        global->parse_error = true;
                                }
                        }
                }

        } else if (isstreq(arg, "-mtime") or isstreq(arg, "-mmin")) {
                if ((val = next_arg(arg)) and
                        (n = node_new(isstreq(arg, "-mtime") ? NODE_MTIME : NODE_MMIN, NULL, NULL))) {
                        parse_number(arg, val, n, NULL);
                }

        } else if (isstreq(arg, "-newer")) {
                if ((val = next_arg(arg))) {
                        struct stat st;
                        if (stat(val, &st) != 0) {
                                fprintf(stderr, "find: %s: %s\n", val, strerror(errno));
                                global->parse_error = true;
                        } else if ((n = node_new(NODE_NEWER, NULL, NULL))) {
                                n->num = st.st_mtime;
                        }
                }

        } else if (isstreq(arg, "-empty")) {
                n = node_new(NODE_EMPTY, NULL, NULL);

        } else if (isstreq(arg, "-print")) {
                global->has_action = true;
                n = node_new(NODE_PRINT, NULL, NULL);

        } else if (isstreq(arg, "-delete")) {
                global->has_action = true;
                global->depth_first = true;
                n = node_new(NODE_DELETE, NULL, NULL);

        } else if (isstreq(arg, "-exec")) {
                global->has_action = true;
                int first = global->pos;
                while ((global->pos < global->argc) and not isstreq(global->argv[global->pos], ";")) {
                        global->pos++;
                }

                int count = global->pos - first;
                if ((global->pos >= global->argc) or (count == 0)) {
                        fprintf(stderr, "find: missing argument to '-exec' (end it with ';')\n");
                        global->parse_error = true;

                } else if ((n = node_new(NODE_EXEC, NULL, NULL))) {
                        n->argv = calloc(count + 1, sizeof(char *));
                        if (n->argv) {
                                memcpy(n->argv, &global->argv[first], count * sizeof(char *));
                        } else {
                                fprintf(stderr, "find: %s\n", strerror(ENOMEM));
                                global->parse_error = true;
                        }
                }
                global->pos++; // ';'

        } else if (isstreq(arg, "-maxdepth") or isstreq(arg, "-mindepth")) {
                node_t tmp;
                if ((val = next_arg(arg)) and parse_number(arg, val, &tmp, NULL)) {
                        if (tmp.cmp != 0) {
                                fprintf(stderr, "find: invalid argument '%s' to '%s'\n", val, arg);
                                global->parse_error = true;
                        } else if (isstreq(arg, "-maxdepth")) {
                                global->maxdepth = (int)min(tmp.num, (i64_t)MAX_DEPTH_LIMIT);
                        } else {
                                global->mindepth = (int)min(tmp.num, (i64_t)MAX_DEPTH_LIMIT);
                        }
                }
                n = global->parse_error ? NULL : node_new(NODE_TRUE, NULL, NULL);

        } else if (isstreq(arg, "-depth")) {
                global->depth_first = true;
                n = node_new(NODE_TRUE, NULL, NULL);

        } else {
                fprintf(stderr, "find: unknown predicate '%s'\n", arg);
                global->parse_error = true;
        }

        if (global->parse_error) {
                node_free(n);
                n = NULL;
        }

        return n;
}

//==============================================================================
/**
 * @brief  Parse AND expression (operator -a or two expressions).
 *
 * @return Node or NULL.
 */
//==============================================================================
static node_t *parse_and(void)
{
        node_t *left = parse_primary();

        while (left and not global->parse_error and (global->pos < global->argc)) {
                const char *arg = global->argv[global->pos];

                if (isstreq(arg, "-o") or isstreq(arg, "-or") or isstreq(arg, ")")) {
                        break;
                }

                if (isstreq(arg, "-a") or isstreq(arg, "-and")) {
                        global->pos++;
                }

                node_t *right = parse_primary();
                if (right == NULL) {
                        if (not global->parse_error) {
                                fprintf(stderr, "find: expected an expression after '%s'\n", arg);
                                global->parse_error = true;
                        }
                        break;
                }

                node_t *n = node_new(NODE_AND, left, right);
                if (n == NULL) {
                        node_free(right);
                        break;
                }
                left = n;
        }

        if (global->parse_error) {
                node_free(left);
                left = NULL;
        }

        return left;
}

//==============================================================================
/**
 * @brief  Parse OR expression.
 *
 * @return Node or NULL.
 */
//==============================================================================
static node_t *parse_or(void)
{
        node_t *left = parse_and();

        while (left and not global->parse_error and (global->pos < global->argc)) {
                const char *arg = global->argv[global->pos];

                if (not(isstreq(arg, "-o") or isstreq(arg, "-or"))) {
                        break;
                }

                global->pos++;

                node_t *right = parse_and();
                if (right == NULL) {
                        if (not global->parse_error) {
                                fprintf(stderr, "find: expected an expression after '%s'\n", arg);
                                global->parse_error = true;
                        }
                        break;
                }

                node_t *n = node_new(NODE_OR, left, right);
                if (n == NULL) {
                        node_free(right);
                        break;
                }
                left = n;
        }

        if (global->parse_error) {
                node_free(left);
                left = NULL;
        }

        return left;
}

//==============================================================================
/**
 * @brief  Compare value with test argument.
 *
 * @param  n            node
 * @param  val          value
 *
 * @return true if matched.
 */
//==============================================================================
static bool compare(const node_t *n, i64_t val)
{
        return (n->cmp > 0) ? (val > n->num) : (n->cmp < 0) ? (val < n->num) : (val == n->num);
}

//==============================================================================
/**
 * @brief  Check if file type matches -type argument.
 *
 * @param  mode         file mode
 * @param  type         type character
 *
 * @return true if matched.
 */
//==============================================================================
static bool type_match(mode_t mode, char type)
{
        switch (type) {
        case 'f':
                return S_ISREG(mode);
        case 'd':
                return S_ISDIR(mode);
        case 'c':
                return S_ISCHR(mode);
        case 'b':
                return S_ISBLK(mode);
        case 'p':
                return S_ISFIFO(mode);
        case 's':
                return S_ISSOCK(mode);
        default:
                return false;
        }
}

//==============================================================================
/**
 * @brief  Check if directory is empty.
 *
 * @param  path         directory path
 *
 * @return true if empty.
 */
//==============================================================================
static bool dir_empty(const char *path)
{
        DIR *dir = opendir(path);
        if (dir == NULL) {
                return false;
        }

        bool empty = true;
        dirent_t *dirent;
        while (empty and (dirent = readdir(dir))) {
                empty = isstreq(dirent->d_name, ".") or isstreq(dirent->d_name, "..");
        }

        closedir(dir);

        return empty;
}

//==============================================================================
/**
 * @brief  Execute command of -exec ('{}' is replaced by path).
 *
 * @param  n            node
 * @param  path         file path
 *
 * @return true if command finished with status 0.
 */
//==============================================================================
static bool execute(const node_t *n, const char *path)
{
        // command line: arguments in single quotes (' is written as '\'')
        size_t len = 1;
        for (char **a = n->argv; *a; a++) {
                const char *s = *a;
                size_t alen = 0;
                for (const char *p = s; *p; p++) {
                        if ((p[0] == '{') and (p[1] == '}')) {
                                for (const char *q = path; *q; q++) {
                                        alen += (*q == '\'') ? 4 : 1;
                                }
                                p++;
                        } else {
                                alen += (*p == '\'') ? 4 : 1;
                        }
                }
                len += alen + 3;
        }

        char *cmd = malloc(len);
        if (cmd == NULL) {
                error(path, strerror(ENOMEM));
                return false;
        }

        char *c = cmd;
        for (char **a = n->argv; *a; a++) {
                if (a != n->argv) {
                        *c++ = ' ';
                }
                *c++ = '\'';
                for (const char *p = *a; *p; p++) {
                        const char *ins = p;
                        size_t cnt = 1;
                        if ((p[0] == '{') and (p[1] == '}')) {
                                ins = path;
                                cnt = strlen(path);
                                p++;
                        }
                        for (size_t i = 0; i < cnt; i++) {
                                if (ins[i] == '\'') {
                                        memcpy(c, "'\\''", 4);
                                        c += 4;
                                } else {
                                        *c++ = ins[i];
                                }
                        }
                }
                *c++ = '\'';
        }
        *c = '\0';

        process_attr_t attr;
        memset(&attr, 0, sizeof(attr));
        attr.fd_stdin = STDIN_FILENO;
        attr.fd_stdout = STDOUT_FILENO;
        attr.fd_stderr = STDERR_FILENO;
        attr.cwd = global->cwd;
        attr.detached = false;

        fflush(stdout);

        bool ok = false;
        pid_t pid = process_create(cmd, &attr);
        if (pid == 0) {
                error(n->argv[0], strerror(errno));
        } else {
                int status = -1;
                if (process_wait(pid, &status, EXEC_TIMEOUT) == 0) {
                        ok = (status == 0);
                }
        }

        free(cmd);

        return ok;
}

//==============================================================================
/**
 * @brief  Evaluate expression for file.
 *
 * @param  n            node
 * @param  f            file
 *
 * @return Result of expression.
 */
//==============================================================================
static bool evaluate(const node_t *n, const file_t *f)
{
        switch (n->type) {
        case NODE_AND:
                return evaluate(n->left, f) and evaluate(n->right, f);

        case NODE_OR:
                return evaluate(n->left, f) or evaluate(n->right, f);

        case NODE_NOT:
                return not evaluate(n->left, f);

        case NODE_TRUE:
                return true;

        case NODE_NAME:
        case NODE_INAME:
                return match(n->str, f->name, n->type == NODE_INAME, false);

        case NODE_PATH:
                return match(n->str, f->path, false, true);

        case NODE_TYPE:
                return type_match(f->st.st_mode, n->str[0]);

        case NODE_SIZE: {
                // size rounded up to units (as GNU find)
                i64_t units = ((i64_t)f->st.st_size + n->unit - 1) / n->unit;
                return compare(n, units);
        }

        case NODE_MTIME:
                return compare(n, (global->now - f->st.st_mtime) / 86400);

        case NODE_MMIN:
                return compare(n, (global->now - f->st.st_mtime + 59) / 60);

        case NODE_NEWER:
                return f->st.st_mtime > n->num;

        case NODE_EMPTY:
                if (S_ISDIR(f->st.st_mode)) {
                        return dir_empty(f->path);
                }
                return S_ISREG(f->st.st_mode) and (f->st.st_size == 0);

        case NODE_PRINT:
                printf("%s\n", f->path);
                return true;

        case NODE_DELETE:
                if (remove(f->path) != 0) {
                        error(f->path, strerror(errno));
                        return false;
                }
                return true;

        case NODE_EXEC:
                return execute(n, f->path);
        }

        return false;
}

//==============================================================================
/**
 * @brief  Compare names (qsort).
 */
//==============================================================================
static int compare_names(const void *a, const void *b)
{
        return strcmp(*(char *const *)a, *(char *const *)b);
}

//==============================================================================
/**
 * @brief  Read sorted directory entry names (list is read before actions, so
 *         deleted or created files do not change iteration).
 *
 * @param  path         directory path
 *
 * @return NULL terminated array of names or NULL on error.
 */
//==============================================================================
static char **read_names(const char *path)
{
        DIR *dir = opendir(path);
        if (dir == NULL) {
                return NULL;
        }

        size_t cap = 8;
        size_t cnt = 0;
        char **names = calloc(cap + 1, sizeof(char *));

        dirent_t *dirent = NULL;
        while (names and (dirent = readdir(dir))) {
                if (isstreq(dirent->d_name, ".") or isstreq(dirent->d_name, "..")) {
                        continue;
                }

                if (cnt == cap) {
                        char **n = realloc(names, (cap * 2 + 1) * sizeof(char *));
                        if (n == NULL) {
                                break;
                        }
                        names = n;
                        cap *= 2;
                }

                names[cnt] = strdup(dirent->d_name);
                if (names[cnt] == NULL) {
                        break;
                }
                names[++cnt] = NULL;
        }

        closedir(dir);

        if (names and dirent) {
                for (size_t i = 0; i < cnt; i++) {
                        free(names[i]);
                }
                free(names);
                names = NULL;
        }

        if (names == NULL) {
                errno = ENOMEM;
        } else {
                qsort(names, cnt, sizeof(char *), compare_names);
        }

        return names;
}

//==============================================================================
/**
 * @brief  Visit file and its content.
 *
 * @param  path         file path
 * @param  depth        depth (0: path from command line)
 */
//==============================================================================
static void visit(const char *path, int depth)
{
        file_t f;
        f.path = path;

        // name: last component (without trailing '/')
        size_t len = strlen(path);
        while ((len > 1) and (path[len - 1] == '/')) {
                len--;
        }
        size_t start = len;
        while ((start > 0) and (path[start - 1] != '/')) {
                start--;
        }

        char *name = strndup(path + start, len - start);
        if (name == NULL) {
                error(path, strerror(ENOMEM));
                return;
        }
        f.name = (*name == '\0') ? "/" : name;

        if (stat(path, &f.st) != 0) {
                error(path, strerror(errno));
                free(name);
                return;
        }

        bool test = (depth >= global->mindepth);

        if (test and not global->depth_first) {
                evaluate(global->root, &f);
        }

        if (S_ISDIR(f.st.st_mode) and (depth < global->maxdepth)) {
                char **names = read_names(path);

                if (names == NULL) {
                        error(path, strerror(errno));
                } else {
                        for (size_t i = 0; names[i] and not process_is_terminate_requested(); i++) {
                                size_t plen = strlen(path);
                                bool slash = (plen > 0) and (path[plen - 1] == '/');
                                char *sub = malloc(plen + strlen(names[i]) + 2);
                                if (sub) {
                                        sprintf(sub, slash ? "%s%s" : "%s/%s", path, names[i]);
                                        visit(sub, depth + 1);
                                        free(sub);
                                } else {
                                        error(path, strerror(ENOMEM));
                                }
                        }

                        for (size_t i = 0; names[i]; i++) {
                                free(names[i]);
                        }
                        free(names);
                }
        }

        if (test and global->depth_first) {
                evaluate(global->root, &f);
        }

        free(name);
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
        if ((argc > 1) and (isstreq(argv[1], "--help") or isstreq(argv[1], "-h"))) {
                print_help(argv[0]);
                return EXIT_SUCCESS;
        }

        // paths: arguments before the first expression argument
        int first = 1;
        while ((first < argc) and (argv[first][0] != '-') and not isstreq(argv[first], "(") and
                not isstreq(argv[first], "!")) {
                first++;
        }

        global->argv = argv;
        global->argc = argc;
        global->pos = first;
        global->maxdepth = MAX_DEPTH_LIMIT;
        global->now = time(NULL);
        getcwd(global->cwd, CWD_LEN);

        node_t *expr = (first < argc) ? parse_or() : NULL;

        if (not global->parse_error and (global->pos < argc)) {
                fprintf(stderr, "find: unexpected '%s'\n", argv[global->pos]);
                global->parse_error = true;
        }

        if (global->parse_error) {
                node_free(expr);
                return EXIT_FAILURE;
        }

        // without action: matching files are printed
        if (not global->has_action) {
                node_t *print = node_new(NODE_PRINT, NULL, NULL);
                if (print == NULL) {
                        node_free(expr);
                        return EXIT_FAILURE;
                }
                expr = expr ? node_new(NODE_AND, expr, print) : print;
                if (expr == NULL) {
                        return EXIT_FAILURE;
                }
        }

        global->root = expr;

        if (first == 1) {
                visit(".", 0);
        } else {
                for (int i = 1; i < first; i++) {
                        visit(argv[i], 0);
                }
        }

        node_free(global->root);

        return global->errors ? EXIT_FAILURE : EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
