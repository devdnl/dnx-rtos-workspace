/*==============================================================================
@file   syslog.h

@author Daniel Zorychta

@brief  System log (messages for the syslogd daemon).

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

/**
\defgroup syslog-h <syslog.h>

The <syslog.h> header declares POSIX functions of the system log: openlog(),
syslog(), vsyslog(), closelog() and setlogmask(). Messages are sent as
datagrams "<PRI>TAG[PID]: MESSAGE" to the UDS socket @ref _PATH_LOG of the
syslogd program (network "unix" must be added by ifadd()). The daemon adds
time stamp and host name. When the daemon does not run, messages are dropped
(option @ref LOG_CONS: written to the stderr) and the functions do not wait.

The kernel log (printk(), program dmesg) is a separate log, syslogd can copy
its messages (option -K).

@b Example
@code
#include <syslog.h>

openlog("mydaemon", LOG_PID, LOG_DAEMON);
syslog(LOG_INFO, "started, %d workers", 4);
syslog(LOG_ERR, "config: %m");     // %m: strerror(errno)
closelog();
@endcode

*/
/**@{*/

#ifndef _SYSLOG_H_
#define _SYSLOG_H_

/*==============================================================================
  Include files
==============================================================================*/
#include <stdarg.h>

#ifdef __cplusplus
extern "C" {
#endif

/*==============================================================================
  Exported macros
==============================================================================*/
/** UDS socket of the syslogd daemon (datagrams). */
#define _PATH_LOG "/run/syslog.sock"

/* priorities (levels) */
#define LOG_EMERG   0 //!< system is unusable
#define LOG_ALERT   1 //!< action must be taken immediately
#define LOG_CRIT    2 //!< critical conditions
#define LOG_ERR     3 //!< error conditions
#define LOG_WARNING 4 //!< warning conditions
#define LOG_NOTICE  5 //!< normal but significant condition
#define LOG_INFO    6 //!< informational
#define LOG_DEBUG   7 //!< debug-level messages

/* facilities */
#define LOG_KERN     (0 << 3)  //!< kernel messages
#define LOG_USER     (1 << 3)  //!< random user-level messages
#define LOG_MAIL     (2 << 3)  //!< mail system
#define LOG_DAEMON   (3 << 3)  //!< system daemons
#define LOG_AUTH     (4 << 3)  //!< security/authorization messages
#define LOG_SYSLOG   (5 << 3)  //!< messages generated internally by syslogd
#define LOG_LPR      (6 << 3)  //!< line printer subsystem
#define LOG_NEWS     (7 << 3)  //!< network news subsystem
#define LOG_UUCP     (8 << 3)  //!< UUCP subsystem
#define LOG_CRON     (9 << 3)  //!< clock daemon
#define LOG_AUTHPRIV (10 << 3) //!< security/authorization messages (private)
#define LOG_FTP      (11 << 3) //!< ftp daemon
#define LOG_LOCAL0   (16 << 3) //!< reserved for local use
#define LOG_LOCAL1   (17 << 3) //!< reserved for local use
#define LOG_LOCAL2   (18 << 3) //!< reserved for local use
#define LOG_LOCAL3   (19 << 3) //!< reserved for local use
#define LOG_LOCAL4   (20 << 3) //!< reserved for local use
#define LOG_LOCAL5   (21 << 3) //!< reserved for local use
#define LOG_LOCAL6   (22 << 3) //!< reserved for local use
#define LOG_LOCAL7   (23 << 3) //!< reserved for local use

#define LOG_PRIMASK           0x07                       //!< mask to extract priority part
#define LOG_FACMASK           0x03F8                     //!< mask to extract facility part
#define LOG_PRI(p)            ((p) & LOG_PRIMASK)        //!< priority of value
#define LOG_FAC(p)            (((p) & LOG_FACMASK) >> 3) //!< facility number of value
#define LOG_MAKEPRI(fac, pri) ((fac) | (pri))            //!< priority value
#define LOG_MASK(pri)         (1 << (pri))               //!< mask for one priority
#define LOG_UPTO(pri)         ((1 << ((pri) + 1)) - 1)   //!< all priorities through pri

/* options of openlog() */
#define LOG_PID    0x01 //!< log the process ID with each message
#define LOG_CONS   0x02 //!< write to stderr if the message cannot be sent to the daemon
#define LOG_ODELAY 0x04 //!< delay open until first syslog() (default)
#define LOG_NDELAY 0x08 //!< open the socket immediately
#define LOG_NOWAIT 0x10 //!< do not wait for child processes (ignored)
#define LOG_PERROR 0x20 //!< write message to stderr as well

/*==============================================================================
  Exported object types
==============================================================================*/

/*==============================================================================
  Exported objects
==============================================================================*/

/*==============================================================================
  Exported functions
==============================================================================*/
//==============================================================================
/**
 * @brief  Function sets parameters of the system log of the process.
 *
 * @param  ident        tag of messages (NULL: program name), the string must
 *                      exist until closelog()
 * @param  option       options (LOG_PID, LOG_CONS, LOG_NDELAY, LOG_PERROR)
 * @param  facility     default facility (e.g. LOG_DAEMON), 0: LOG_USER
 */
//==============================================================================
extern void openlog(const char *ident, int option, int facility);

//==============================================================================
/**
 * @brief  Function sends message to the system log.
 *
 * Format is the same as printf(), additionally %m is replaced by strerror(errno).
 *
 * @param  priority     priority and optional facility (e.g. LOG_ERR | LOG_DAEMON)
 * @param  format       message format
 */
//==============================================================================
extern void syslog(int priority, const char *format, ...) __attribute__((format(__printf__, 2, 3)));

//==============================================================================
/**
 * @brief  Function sends message to the system log (variable argument list).
 *
 * @param  priority     priority and optional facility
 * @param  format       message format
 * @param  ap           arguments
 */
//==============================================================================
extern void vsyslog(int priority, const char *format, va_list ap);

//==============================================================================
/**
 * @brief  Function closes the socket of the system log.
 */
//==============================================================================
extern void closelog(void);

//==============================================================================
/**
 * @brief  Function sets mask of logged priorities.
 *
 * @param  mask         new mask (LOG_MASK(), LOG_UPTO()), 0: mask not changed
 *
 * @return Previous mask.
 */
//==============================================================================
extern int setlogmask(int mask);

/*==============================================================================
  Exported inline functions
==============================================================================*/

#ifdef __cplusplus
}
#endif

#endif /* _SYSLOG_H_ */

/**@}*/
/*==============================================================================
  End of file
==============================================================================*/
