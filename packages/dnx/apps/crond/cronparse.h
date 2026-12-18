/*==============================================================================
File    cronparse.h

Author  Daniel Zorychta

Brief   Parser of time fields of cron tables (crond, crontab).

        Fields: minute (0-59), hour (0-23), day of month (1-31), month (1-12
        or jan-dec), day of week (0-7 or sun-sat, 0 and 7: Sunday). Field
        items: "*", "N", "N-M", "*" or "N-M" with step "/S", lists separated
        by commas. Keywords @reboot, @yearly (@annually), @monthly, @weekly,
        @daily (@midnight), @hourly. When both day of month and day of week are restricted, the
        job runs when any of them matches (as Vixie cron).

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

#pragma once

/*==============================================================================
  Include files
==============================================================================*/
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include <dnx/misc.h>

/*==============================================================================
  Exported macros
==============================================================================*/
#define CRON_DEFAULT_TABLE "/etc/crontab"
#define CRON_DEFAULT_SPOOL "/var/spool/cron"

/*==============================================================================
  Exported object types
==============================================================================*/
/** Time specification of job. */
typedef struct {
        u64_t minute; //!< bits 0..59
        u32_t hour;   //!< bits 0..23
        u32_t dom;    //!< bits 1..31
        u16_t month;  //!< bits 1..12
        u8_t dow;     //!< bits 0..6 (0: Sunday)
        bool dom_any; //!< day of month is *
        bool dow_any; //!< day of week is *
        bool reboot;  //!< @reboot
} cron_time_t;

/*==============================================================================
  Exported inline functions
==============================================================================*/
//==============================================================================
/**
 * @brief  Parse number or name of field item.
 *
 * @param  s            string (moved after the item)
 * @param  names        names of values (3 characters), NULL: none
 * @param  first        value of the first name
 *
 * @return Value or -1.
 */
//==============================================================================
static inline int cron_parse_value(const char **s, const char *names, int first)
{
        if (isdigit((unsigned char)**s)) {
                int v = 0;
                while (isdigit((unsigned char)**s)) {
                        v = v * 10 + (**s - '0');
                        (*s)++;
                        if (v > 1000) {
                                return -1;
                        }
                }
                return v;
        }

        if (names and isalpha((unsigned char)(*s)[0]) and isalpha((unsigned char)(*s)[1]) and
                isalpha((unsigned char)(*s)[2])) {
                for (int i = 0; names[i * 3]; i++) {
                        if (strncasecmp(&names[i * 3], *s, 3) == 0) {
                                *s += 3;
                                return first + i;
                        }
                }
        }

        return -1;
}

//==============================================================================
/**
 * @brief  Parse field of time specification.
 *
 * @param  s            string (moved after the field and spaces)
 * @param  min          minimal value
 * @param  max          maximal value
 * @param  names        names of values (NULL: none)
 * @param  first        value of the first name
 * @param  bits         result bits
 * @param  any          true when the field is *
 *
 * @return true on success.
 */
//==============================================================================
static inline bool cron_parse_field(const char **s, int min, int max, const char *names, int first,
        u64_t *bits, bool *any)
{
        *bits = 0;
        *any = false;

        for (;;) {
                int lo, hi, step = 1;

                if (**s == '*') {
                        (*s)++;
                        lo = min;
                        hi = max;
                        *any = (**s != '/');
                } else {
                        lo = cron_parse_value(s, names, first);
                        hi = lo;
                        if (**s == '-') {
                                (*s)++;
                                hi = cron_parse_value(s, names, first);
                        }
                        if ((lo < min) or (hi > max) or (hi < lo)) {
                                return false;
                        }
                }

                if (**s == '/') {
                        (*s)++;
                        step = cron_parse_value(s, NULL, 0);
                        if (step <= 0) {
                                return false;
                        }
                        if (lo == hi) {
                                hi = max; // N/S: from N to max
                        }
                }

                for (int v = lo; v <= hi; v += step) {
                        *bits |= (u64_t)1 << v;
                }

                if (**s == ',') {
                        (*s)++;
                        *any = false;
                        continue;
                }

                break;
        }

        if ((**s != ' ') and (**s != '\t')) {
                return false;
        }

        while ((**s == ' ') or (**s == '\t')) {
                (*s)++;
        }

        return true;
}

//==============================================================================
/**
 * @brief  Parse time specification of table line.
 *
 * @param  line         line (moved after the time specification and spaces)
 * @param  t            result
 *
 * @return true on success.
 */
//==============================================================================
static inline bool cron_parse_time(const char **line, cron_time_t *t)
{
        static const struct {
                const char *name;
                const char *spec;
        } KEYWORD[] = {
                {"@yearly", "0 0 1 1 * "},
                {"@annually", "0 0 1 1 * "},
                {"@monthly", "0 0 1 * * "},
                {"@weekly", "0 0 * * 0 "},
                {"@daily", "0 0 * * * "},
                {"@midnight", "0 0 * * * "},
                {"@hourly", "0 * * * * "},
        };

        memset(t, 0, sizeof(*t));

        const char *s = *line;

        if (*s == '@') {
                size_t len = strcspn(s, " \t");

                if ((len == 7) and (strncmp(s, "@reboot", 7) == 0)) {
                        t->reboot = true;
                        s += len;
                        while ((*s == ' ') or (*s == '\t')) {
                                s++;
                        }
                        *line = s;
                        return (*s != '\0');
                }

                for (size_t i = 0; i < ARRAY_SIZE(KEYWORD); i++) {
                        if ((strlen(KEYWORD[i].name) == len) and (strncmp(s, KEYWORD[i].name, len) == 0)) {
                                const char *spec = KEYWORD[i].spec;
                                if (not cron_parse_time(&spec, t)) {
                                        return false;
                                }
                                s += len;
                                while ((*s == ' ') or (*s == '\t')) {
                                        s++;
                                }
                                *line = s;
                                return (*s != '\0');
                        }
                }

                return false;
        }

        u64_t bits;
        bool any;

        if (not cron_parse_field(&s, 0, 59, NULL, 0, &bits, &any)) {
                return false;
        }
        t->minute = bits;

        if (not cron_parse_field(&s, 0, 23, NULL, 0, &bits, &any)) {
                return false;
        }
        t->hour = bits;

        if (not cron_parse_field(&s, 1, 31, NULL, 0, &bits, &t->dom_any)) {
                return false;
        }
        t->dom = bits;

        if (not cron_parse_field(&s, 1, 12, "janfebmaraprmayjunjulaugsepoctnovdec", 1, &bits, &any)) {
                return false;
        }
        t->month = bits;

        if (not cron_parse_field(&s, 0, 7, "sunmontuewedthufrisat", 0, &bits, &t->dow_any)) {
                return false;
        }
        t->dow = (bits & 0x7F) | ((bits & 0x80) ? 1 : 0);

        *line = s;

        return true;
}

//==============================================================================
/**
 * @brief  Check that time matches specification.
 *
 * @param  t            specification
 * @param  tm           time
 *
 * @return true if job should run.
 */
//==============================================================================
static inline bool cron_match(const cron_time_t *t, const struct tm *tm)
{
        if (t->reboot) {
                return false;
        }

        if (not(t->minute & ((u64_t)1 << tm->tm_min)) or not(t->hour & ((u32_t)1 << tm->tm_hour)) or
                not(t->month & (1 << (tm->tm_mon + 1)))) {
                return false;
        }

        bool dom = (t->dom & ((u32_t)1 << tm->tm_mday)) != 0;
        bool dow = (t->dow & (1 << tm->tm_wday)) != 0;

        if (t->dom_any or t->dow_any) {
                return dom and dow;
        }

        return dom or dow;
}

/*==============================================================================
  End of file
==============================================================================*/
