/*==============================================================================
File    syslog.c

Author  Daniel Zorychta

Brief   System log (messages for the syslogd daemon).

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
#include <iso646.h>
#include <syslog.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <dnx/net.h>
#include <dnx/thread.h>
#include "syscall.h"
#include "common.h"

/*==============================================================================
  Local macros
==============================================================================*/
#define SYSLOG_NETNAME  "unix"
#define SYSLOG_MSG_SIZE 256 //!< maximal datagram (longer messages are truncated)
#define SYSLOG_TAG_SIZE 24  //!< tag of program name (ident not given)

#define get_appctx() ((_libc_app_ctx_t *)_libc_appctx_get())

/*==============================================================================
  Local object types
==============================================================================*/
typedef struct {
        futex_t lock;
        SOCKET *sock;
        const char *ident;
        char tag[SYSLOG_TAG_SIZE];
        int option;
        int facility;
        int mask;
} syslog_ctx_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/
static syslog_ctx_t *get_ctx(void);
static void open_socket(syslog_ctx_t *ctx);

/*==============================================================================
  Local objects
==============================================================================*/

/*==============================================================================
  Exported objects
==============================================================================*/

/*==============================================================================
  External objects
==============================================================================*/

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  Function returns system log context of the process (created at the
 *         first use).
 *
 * @return Context or NULL when there is no memory.
 */
//==============================================================================
static syslog_ctx_t *get_ctx(void)
{
        _libc_app_ctx_t *app = get_appctx();
        if (not app) {
                return NULL;
        }

        if (not app->_syslog) {
                syslog_ctx_t *ctx = calloc(1, sizeof(syslog_ctx_t));
                if (not ctx) {
                        return NULL;
                }

                futex_init(&ctx->lock);
                ctx->facility = LOG_USER;
                ctx->mask = LOG_UPTO(LOG_DEBUG);

                /* the first thread wins, other one frees its context */
                futex_lock(&app->_files_lock, WAIT_FOREVER_MS);
                if (not app->_syslog) {
                        app->_syslog = ctx;
                        ctx = NULL;
                }
                futex_unlock(&app->_files_lock);

                free(ctx);
        }

        return app->_syslog;
}

//==============================================================================
/**
 * @brief  Function opens socket of the system log (context locked).
 *
 * @param  ctx          context
 */
//==============================================================================
static void open_socket(syslog_ctx_t *ctx)
{
        if (not ctx->sock) {
                int err = errno;
                ctx->sock = socket_open(SYSLOG_NETNAME, NET_SOCKET_TYPE__DATAGRAM, 0);
                if (ctx->sock) {
                        socket_set_send_timeout(ctx->sock, 0);
                }
                errno = err;
        }
}

//==============================================================================
/**
 * @brief  Function sets parameters of the system log of the process.
 *
 * @param  ident        tag of messages (NULL: program name)
 * @param  option       options
 * @param  facility     default facility
 */
//==============================================================================
void openlog(const char *ident, int option, int facility)
{
        syslog_ctx_t *ctx = get_ctx();
        if (ctx) {
                futex_lock(&ctx->lock, WAIT_FOREVER_MS);

                ctx->ident = ident;
                ctx->option = option;
                ctx->facility = (facility & LOG_FACMASK) ? (facility & LOG_FACMASK) : LOG_USER;

                if (option & LOG_NDELAY) {
                        open_socket(ctx);
                }

                futex_unlock(&ctx->lock);
        }
}

//==============================================================================
/**
 * @brief  Function sends message to the system log.
 *
 * @param  priority     priority and optional facility
 * @param  format       message format
 */
//==============================================================================
void syslog(int priority, const char *format, ...)
{
        va_list ap;
        va_start(ap, format);
        vsyslog(priority, format, ap);
        va_end(ap);
}

//==============================================================================
/**
 * @brief  Function sends message to the system log (variable argument list).
 *
 * @param  priority     priority and optional facility
 * @param  format       message format
 * @param  ap           arguments
 */
//==============================================================================
void vsyslog(int priority, const char *format, va_list ap)
{
        int err = errno;

        syslog_ctx_t *ctx = get_ctx();
        if (not ctx or not format or not(ctx->mask & LOG_MASK(LOG_PRI(priority)))) {
                return;
        }

        char *msg = malloc(SYSLOG_MSG_SIZE);
        char *fmt = NULL;
        if (not msg) {
                return;
        }

        /* %m is replaced by error description (% characters are doubled) */
        if (strstr(format, "%m")) {
                const char *estr = strerror(err);
                size_t len = strlen(format) + 1;
                for (const char *p = estr; *p; p++) {
                        len += (*p == '%') ? 2 : 1;
                }

                for (const char *p = format; (p = strstr(p, "%m")); p += 2) {
                        len += strlen(estr) * 2;
                }

                fmt = malloc(len);
                if (fmt) {
                        char *d = fmt;
                        for (const char *p = format; *p; p++) {
                                if ((p[0] == '%') and (p[1] == '%')) {
                                        *d++ = *p++;
                                        *d++ = *p;

                                } else if ((p[0] == '%') and (p[1] == 'm')) {
                                        for (const char *e = estr; *e; e++) {
                                                if (*e == '%') {
                                                        *d++ = '%';
                                                }
                                                *d++ = *e;
                                        }
                                        p++;

                                } else {
                                        *d++ = *p;
                                }
                        }
                        *d = '\0';
                        format = fmt;
                }
        }

        futex_lock(&ctx->lock, WAIT_FOREVER_MS);

        if (not(priority & LOG_FACMASK)) {
                priority |= ctx->facility;
        }

        const char *tag = ctx->ident;
        if (not tag) {
                if (ctx->tag[0] == '\0') {
                        process_stat_t stat = {.cmdline_buf = ctx->tag, .cmdline_len = sizeof(ctx->tag)};
                        if (process_stat(getpid(), &stat) == 0) {
                                ctx->tag[strcspn(ctx->tag, " ")] = '\0';
                                char *slash = strrchr(ctx->tag, '/');
                                if (slash) {
                                        memmove(ctx->tag, slash + 1, strlen(slash + 1) + 1);
                                }
                        }
                        if (ctx->tag[0] == '\0') {
                                strlcpy(ctx->tag, "app", sizeof(ctx->tag));
                        }
                }
                tag = ctx->tag;
        }

        int n;
        if (ctx->option & LOG_PID) {
                n = snprintf(msg, SYSLOG_MSG_SIZE, "<%d>%s[%d]: ", priority & (LOG_FACMASK | LOG_PRIMASK),
                        tag, (int)getpid());
        } else {
                n = snprintf(msg, SYSLOG_MSG_SIZE, "<%d>%s: ", priority & (LOG_FACMASK | LOG_PRIMASK), tag);
        }

        if ((n > 0) and (n < SYSLOG_MSG_SIZE)) {
                int hdr = n;
                vsnprintf(msg + n, SYSLOG_MSG_SIZE - n, format, ap);
                n = strlen(msg);

                /* the last new line is not part of message */
                if ((n > hdr) and (msg[n - 1] == '\n')) {
                        msg[--n] = '\0';
                }

                open_socket(ctx);

                bool sent = false;
                if (ctx->sock) {
                        NET_UDS_sockaddr_t addr;
                        memset(&addr, 0, sizeof(addr));
                        strlcpy(addr.path, _PATH_LOG, sizeof(addr.path));
                        sent = socket_sendto(ctx->sock, msg, n, NET_FLAGS__COPY, &addr, sizeof(addr)) == n;
                }

                if ((ctx->option & LOG_PERROR) or (not sent and (ctx->option & LOG_CONS))) {
                        const char *text = strchr(msg, '>') + 1;
                        fprintf(stderr, "%s\n", text);
                }
        }

        futex_unlock(&ctx->lock);

        free(fmt);
        free(msg);

        errno = err;
}

//==============================================================================
/**
 * @brief  Function closes the socket of the system log.
 */
//==============================================================================
void closelog(void)
{
        _libc_app_ctx_t *app = get_appctx();
        if (app and app->_syslog) {
                syslog_ctx_t *ctx = app->_syslog;

                futex_lock(&ctx->lock, WAIT_FOREVER_MS);
                if (ctx->sock) {
                        socket_close(ctx->sock);
                        ctx->sock = NULL;
                }
                ctx->ident = NULL;
                futex_unlock(&ctx->lock);
        }
}

//==============================================================================
/**
 * @brief  Function sets mask of logged priorities.
 *
 * @param  mask         new mask, 0: not changed
 *
 * @return Previous mask.
 */
//==============================================================================
int setlogmask(int mask)
{
        syslog_ctx_t *ctx = get_ctx();
        if (not ctx) {
                return 0;
        }

        int old = ctx->mask;
        if (mask) {
                ctx->mask = mask;
        }

        return old;
}

/*==============================================================================
  End of file
==============================================================================*/
