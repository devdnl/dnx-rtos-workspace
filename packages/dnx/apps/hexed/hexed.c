/*==============================================================================
@file   hexed.c

@author Daniel Zorychta

@brief  Hexadecimal (binary) file editor in overwrite mode.

        The file is never loaded as a whole: visible part is read to a window
        buffer and changed bytes are kept in a sorted list of changes, which
        is written to the file on save (only changed bytes). File size is never
        changed, so block and character devices can be edited as well.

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
#include <stdint.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <dnx/misc.h>
#include <tui.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define VERSION         "1.0"
#define WIN_MIN         2048 /* minimal size of the window buffer */
#define WIN_ALIGN       512  /* window starts at multiple of this (device blocks) */
#define SEARCH_CHUNK    1024 /* search and write buffer */
#define PATTERN_MAX     64   /* search and fill pattern */
#define UNDO_MAX        4096 /* undo records, also limit of fill/paste with undo */
#define UNDO_MIN_CAP    64
#define CHANGES_MIN_CAP 64
#define INPUT_LEN       128
#define MSG_LEN         128
#define INSPECT_LEN     160
#define ABORT_CHECK     32 /* search chunks between checks of Esc key */

#define ATTR_DATA     TUI_ATTR_DEFAULT
#define ATTR_OFFSET   TUI_ATTR(TUI_CYAN, TUI_DEFAULT)
#define ATTR_CHANGED  (TUI_ATTR(TUI_BRIGHT(TUI_YELLOW), TUI_DEFAULT) | TUI_BOLD)
#define ATTR_CURSOR   (TUI_ATTR_DEFAULT | TUI_REVERSE)
#define ATTR_CURSOR2  (TUI_ATTR_DEFAULT | TUI_UNDERLINE)
#define ATTR_SELECT   TUI_ATTR(TUI_BLACK, TUI_CYAN)
#define ATTR_FOUND    TUI_ATTR(TUI_BLACK, TUI_GREEN)
#define ATTR_BAR      (TUI_ATTR_DEFAULT | TUI_REVERSE)
#define ATTR_INSPECT  TUI_ATTR(TUI_CYAN, TUI_DEFAULT)
#define ATTR_MSG      (TUI_ATTR(TUI_BRIGHT(TUI_WHITE), TUI_DEFAULT) | TUI_BOLD)
#define ATTR_KEY      TUI_ATTR_DEFAULT
#define ATTR_KEY_TEXT TUI_ATTR(TUI_BLACK, TUI_CYAN)

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
/* undo record: state of the list of changes at offset before an edit */
typedef struct {
        uint64_t off;
        uint32_t group; /* records of one command */
        uint8_t old;    /* changed value before edit (valid if had) */
        bool had;       /* offset was in the list of changes before edit */
} undo_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/
static void set_msg(const char *fmt, ...) __attribute__((format(__printf__, 1, 2)));

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        tui_t *tui;
        FILE *f;
        const char *name;
        uint64_t size;
        bool readonly;
        bool device;

        /* window of original file content */
        uint8_t *win;
        size_t win_cap;
        size_t win_len;
        uint64_t win_off;
        bool win_valid;
        bool win_error;

        /* changes sorted by offset */
        uint64_t *chg_off;
        uint8_t *chg_val;
        size_t chg_n;
        size_t chg_cap;

        /* undo records (ring buffer when full) */
        undo_t *undo;
        size_t undo_cap;
        size_t undo_head;
        size_t undo_n;
        uint32_t group;

        /* view */
        uint64_t cur;
        uint64_t top;
        int nib; /* 1: high nibble of cursor byte was typed */
        bool ascii;
        int bpl;       /* bytes per line */
        int bpl_force; /* bytes per line from command line (0: auto) */
        int ow;        /* offset width */
        int rows;      /* data rows */
        bool mark;
        uint64_t mark_off;
        bool hl;
        uint64_t hl_off;
        int hl_len;
        bool big_endian;
        bool quit;

        /* search */
        uint8_t pat[PATTERN_MAX];
        bool pat_any[PATTERN_MAX];
        int pat_len;

        /* clipboard */
        uint8_t *clip;
        size_t clip_len;

        char msg[MSG_LEN];
        char input[INPUT_LEN];
        char search_input[INPUT_LEN]; /* last search pattern (initial text of next search) */
        char line[INSPECT_LEN];
};

static const char *const HELP_TEXT = "hexed " VERSION " - hexadecimal file editor (overwrite mode)\n"
                                     "\n"
                                     "Arrows, PgUp/PgDn  move;  Home/End  line start/end\n"
                                     "^Home/^End, M-\\/M-/  file start/end\n"
                                     "Tab        switch hex/ASCII column\n"
                                     "0-9 A-F    edit hex column;  characters edit ASCII column\n"
                                     "Del, ^D    restore original byte;  ^Z, M-U  undo\n"
                                     "F2  ^S     save changes\n"
                                     "F3  ^B     mark start/end of range (Esc cancels)\n"
                                     "F4  M-F    fill range with bytes\n"
                                     "F5  M-C    copy range;  F6  M-V  paste (overwrite)\n"
                                     "F7  ^W     search;  ^N/S-F7 next;  ^P previous\n"
                                     "           hex bytes (?? any byte) or \"text\"\n"
                                     "F8  ^G     go to offset (hex, #dec, +/- relative, end)\n"
                                     "F9         little/big endian in inspector line\n"
                                     "F10 ^X ^Q  quit;  ^L redraw\n"
                                     "Esc+digit works as F key.";

static const char *const KEYBAR[] = {
        "Help",
        "Save",
        "Mark",
        "Fill",
        "Copy",
        "Paste",
        "Search",
        "Goto",
        "Endian",
        "Quit",
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(hexed, STACK_DEPTH_LARGE);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief Set status message shown in place of inspector line.
 */
//==============================================================================
static void set_msg(const char *fmt, ...)
{
        va_list args;
        va_start(args, fmt);
        vsnprintf(global->msg, sizeof(global->msg), fmt, args);
        va_end(args);
}

//==============================================================================
/**
 * @brief Parse unsigned 64-bit number.
 *
 * @param str   string
 * @param base  0: C style prefix (0x hex, else decimal), 10 or 16
 * @param val   result
 *
 * @return true on success (whole string is a number).
 */
//==============================================================================
static bool parse_u64(const char *str, int base, uint64_t *val)
{
        if (base == 0) {
                if ((str[0] == '0') and ((str[1] == 'x') or (str[1] == 'X'))) {
                        str += 2;
                        base = 16;
                } else {
                        base = 10;
                }
        } else if ((base == 16) and (str[0] == '0') and ((str[1] == 'x') or (str[1] == 'X'))) {
                str += 2;
        }

        if (*str == '\0') {
                return false;
        }

        uint64_t v = 0;

        for (; *str; str++) {
                int d;

                if ((*str >= '0') and (*str <= '9')) {
                        d = *str - '0';
                } else if ((*str >= 'a') and (*str <= 'f')) {
                        d = *str - 'a' + 10;
                } else if ((*str >= 'A') and (*str <= 'F')) {
                        d = *str - 'A' + 10;
                } else {
                        return false;
                }

                if (d >= base) {
                        return false;
                }

                if (v > (UINT64_MAX - d) / base) {
                        return false;
                }

                v = v * base + d;
        }

        *val = v;
        return true;
}

//==============================================================================
/**
 * @brief Hex digit value or -1.
 */
//==============================================================================
static int hex_digit(int c)
{
        if ((c >= '0') and (c <= '9')) {
                return c - '0';
        } else if ((c >= 'a') and (c <= 'f')) {
                return c - 'a' + 10;
        } else if ((c >= 'A') and (c <= 'F')) {
                return c - 'A' + 10;
        } else {
                return -1;
        }
}

//==============================================================================
/**
 * @brief Parse pattern: hex bytes (spaces optional, ?? any byte if allowed)
 *        or "text".
 *
 * @return pattern length, 0 on error.
 */
//==============================================================================
static int parse_pattern(const char *str, uint8_t *pat, bool *any, bool allow_any)
{
        int len = 0;

        while (*str == ' ') {
                str++;
        }

        if (*str == '"') {
                str++;
                size_t n = strlen(str);
                if ((n > 0) and (str[n - 1] == '"')) {
                        n--;
                }

                for (size_t i = 0; (i < n) and (len < PATTERN_MAX); i++) {
                        pat[len] = str[i];
                        any[len] = false;
                        len++;
                }

                return (n <= PATTERN_MAX) ? len : 0;
        }

        while (*str) {
                if (*str == ' ') {
                        str++;
                        continue;
                }

                if (len == PATTERN_MAX) {
                        return 0;
                }

                if (allow_any and (str[0] == '?') and (str[1] == '?')) {
                        pat[len] = 0;
                        any[len] = true;
                } else {
                        int h = hex_digit(str[0]);
                        int l = (h >= 0) ? hex_digit(str[1]) : -1;
                        if (l < 0) {
                                return 0;
                        }

                        pat[len] = (h << 4) | l;
                        any[len] = false;
                }

                len++;
                str += 2;
        }

        return len;
}

//==============================================================================
/**
 * @brief Find offset in the list of changes.
 *
 * @param off   offset
 * @param idx   index of offset or position to insert it
 *
 * @return true if offset is changed.
 */
//==============================================================================
static bool chg_find(uint64_t off, size_t *idx)
{
        size_t lo = 0;
        size_t hi = global->chg_n;

        while (lo < hi) {
                size_t mid = lo + (hi - lo) / 2;

                if (global->chg_off[mid] < off) {
                        lo = mid + 1;
                } else {
                        hi = mid;
                }
        }

        *idx = lo;
        return (lo < global->chg_n) and (global->chg_off[lo] == off);
}

//==============================================================================
/**
 * @brief Changed value of offset.
 *
 * @return true if offset is changed.
 */
//==============================================================================
static bool chg_get(uint64_t off, uint8_t *val)
{
        size_t idx;

        if (chg_find(off, &idx)) {
                *val = global->chg_val[idx];
                return true;
        }

        return false;
}

//==============================================================================
/**
 * @brief Reserve place for one more change.
 */
//==============================================================================
static bool chg_reserve(void)
{
        if (global->chg_n < global->chg_cap) {
                return true;
        }

        size_t cap = global->chg_cap ? global->chg_cap * 2 : CHANGES_MIN_CAP;

        uint64_t *off = realloc(global->chg_off, cap * sizeof(uint64_t));
        if (not off) {
                return false;
        }

        global->chg_off = off;

        uint8_t *val = realloc(global->chg_val, cap);
        if (not val) {
                return false;
        }

        global->chg_val = val;
        global->chg_cap = cap;
        return true;
}

//==============================================================================
/**
 * @brief Set changed value of offset (place must be reserved).
 */
//==============================================================================
static void chg_set(uint64_t off, uint8_t val)
{
        size_t idx;

        if (not chg_find(off, &idx)) {
                size_t n = global->chg_n - idx;
                memmove(&global->chg_off[idx + 1], &global->chg_off[idx], n * sizeof(uint64_t));
                memmove(&global->chg_val[idx + 1], &global->chg_val[idx], n);
                global->chg_off[idx] = off;
                global->chg_n++;
        }

        global->chg_val[idx] = val;
}

//==============================================================================
/**
 * @brief Remove offset from the list of changes.
 */
//==============================================================================
static void chg_del(uint64_t off)
{
        size_t idx;

        if (chg_find(off, &idx)) {
                size_t n = global->chg_n - idx - 1;
                memmove(&global->chg_off[idx], &global->chg_off[idx + 1], n * sizeof(uint64_t));
                memmove(&global->chg_val[idx], &global->chg_val[idx + 1], n);
                global->chg_n--;
        }
}

//==============================================================================
/**
 * @brief Remove all changes and undo records.
 */
//==============================================================================
static void chg_clear(void)
{
        global->chg_n = 0;
        global->undo_n = 0;
        global->undo_head = 0;
}

//==============================================================================
/**
 * @brief Read data of file (without changes).
 *
 * @return number of read bytes.
 */
//==============================================================================
static size_t read_raw(uint64_t off, uint8_t *buf, size_t len)
{
        if (fseek(global->f, off, SEEK_SET) != 0) {
                clearerr(global->f);
                return 0;
        }

        size_t n = fread(buf, 1, len, global->f);
        clearerr(global->f);
        return n;
}

//==============================================================================
/**
 * @brief Read data of file with applied changes. Not readable bytes are 0.
 *
 * @return true if all bytes were read.
 */
//==============================================================================
static bool read_data(uint64_t off, uint8_t *buf, size_t len)
{
        size_t n = read_raw(off, buf, len);
        if (n < len) {
                memset(&buf[n], 0, len - n);
        }

        size_t idx;
        chg_find(off, &idx);

        while ((idx < global->chg_n) and (global->chg_off[idx] < off + len)) {
                buf[global->chg_off[idx] - off] = global->chg_val[idx];
                idx++;
        }

        return n == len;
}

//==============================================================================
/**
 * @brief Load window of original data from offset (aligned down).
 */
//==============================================================================
static void load_window(uint64_t off)
{
        uint64_t base = off - (off % WIN_ALIGN);
        uint64_t avail = global->size - base;
        size_t len = (avail < global->win_cap) ? (size_t)avail : global->win_cap;

        global->win_off = base;
        global->win_len = read_raw(base, global->win, len);
        global->win_valid = true;

        if (global->win_len < len) {
                if (not global->win_error) {
                        set_msg("Read error at 0x%llX: %s", (unsigned long long)(base + global->win_len),
                                strerror(errno ? errno : EIO));
                }

                global->win_error = true;
        } else {
                global->win_error = false;
        }
}

//==============================================================================
/**
 * @brief Original byte of file.
 *
 * @return byte value or -1 if not readable.
 */
//==============================================================================
static int orig_byte(uint64_t off)
{
        if (off >= global->size) {
                return -1;
        }

        if (not global->win_valid or (off < global->win_off) or (off >= global->win_off + global->win_cap)) {
                load_window(off);
        }

        if (off >= global->win_off + global->win_len) {
                return -1;
        }

        return global->win[off - global->win_off];
}

//==============================================================================
/**
 * @brief Byte of file with changes.
 *
 * @return byte value or -1 if not readable.
 */
//==============================================================================
static int get_byte(uint64_t off)
{
        uint8_t val;

        if (chg_get(off, &val)) {
                return val;
        }

        return orig_byte(off);
}

//==============================================================================
/**
 * @brief Add undo record (oldest record is dropped when buffer is full).
 */
//==============================================================================
static bool undo_push(uint64_t off)
{
        if ((global->undo_n == global->undo_cap) and (global->undo_cap < UNDO_MAX)) {
                size_t cap = global->undo_cap ? global->undo_cap * 2 : UNDO_MIN_CAP;
                cap = (cap > UNDO_MAX) ? UNDO_MAX : cap;

                undo_t *undo = realloc(global->undo, cap * sizeof(undo_t));
                if (not undo) {
                        return false;
                }

                global->undo = undo;
                global->undo_cap = cap;
        }

        undo_t *rec;

        if (global->undo_n < global->undo_cap) {
                rec = &global->undo[(global->undo_head + global->undo_n) % global->undo_cap];
                global->undo_n++;
        } else {
                rec = &global->undo[global->undo_head];
                global->undo_head = (global->undo_head + 1) % global->undo_cap;
        }

        rec->off = off;
        rec->group = global->group;
        rec->had = chg_get(off, &rec->old);

        return true;
}

//==============================================================================
/**
 * @brief Undo last command.
 */
//==============================================================================
static void undo(void)
{
        if (global->undo_n == 0) {
                set_msg("Nothing to undo");
                return;
        }

        uint32_t group = global->undo[(global->undo_head + global->undo_n - 1) % global->undo_cap].group;
        int n = 0;

        while (global->undo_n > 0) {
                undo_t *rec = &global->undo[(global->undo_head + global->undo_n - 1) % global->undo_cap];
                if (rec->group != group) {
                        break;
                }

                if (rec->had) {
                        chg_set(rec->off, rec->old); /* offset is in list or place was freed */
                } else {
                        chg_del(rec->off);
                }

                global->cur = rec->off;
                global->undo_n--;
                n++;
        }

        global->nib = 0;
        set_msg("Undone %d byte%s", n, (n == 1) ? "" : "s");
}

//==============================================================================
/**
 * @brief Set byte value (with undo record). Value equal to original byte
 *        removes the change.
 *
 * @return true on success.
 */
//==============================================================================
static bool set_byte(uint64_t off, uint8_t val)
{
        if (global->readonly) {
                set_msg("File is read-only");
                return false;
        }

        if (off >= global->size) {
                return false;
        }

        uint8_t cur;
        bool changed = chg_get(off, &cur);
        int orig = orig_byte(off);

        if (changed ? (cur == val) : (orig == val)) {
                return true;
        }

        if (not chg_reserve() or not undo_push(off)) {
                set_msg("Not enough memory");
                return false;
        }

        if (orig == val) {
                chg_del(off);
        } else {
                chg_set(off, val);
        }

        return true;
}

//==============================================================================
/**
 * @brief Selected range.
 *
 * @return true if range is marked.
 */
//==============================================================================
static bool selection(uint64_t *lo, uint64_t *hi)
{
        if (not global->mark) {
                return false;
        }

        *lo = (global->mark_off < global->cur) ? global->mark_off : global->cur;
        *hi = (global->mark_off < global->cur) ? global->cur : global->mark_off;
        return true;
}

//==============================================================================
/**
 * @brief Width of data line for number of bytes per line.
 */
//==============================================================================
static int line_width(int bpl)
{
        int gaps = (bpl > 8) ? (bpl / 8 - 1) : 0;
        return global->ow + 2 + bpl * 3 + gaps + 1 + bpl;
}

//==============================================================================
/**
 * @brief Column of byte in hex part.
 */
//==============================================================================
static int hex_x(int i)
{
        return global->ow + 2 + i * 3 + ((global->bpl > 8) ? (i / 8) : 0);
}

//==============================================================================
/**
 * @brief Column of byte in ASCII part.
 */
//==============================================================================
static int ascii_x(int i)
{
        int gaps = (global->bpl > 8) ? (global->bpl / 8 - 1) : 0;
        return global->ow + 2 + global->bpl * 3 + gaps + 1 + i;
}

//==============================================================================
/**
 * @brief Compute layout from terminal size and keep cursor visible.
 */
//==============================================================================
static void layout(void)
{
        int cols = tui_cols(global->tui);
        int rows = tui_rows(global->tui);

        global->rows = (rows > 4) ? rows - 3 : 1;

        if (global->bpl_force) {
                global->bpl = global->bpl_force;
        } else {
                static const int BPL[] = {32, 16, 8, 4};
                global->bpl = 4;

                for (size_t i = 0; i < sizeof(BPL) / sizeof(BPL[0]); i++) {
                        if (line_width(BPL[i]) <= cols) {
                                global->bpl = BPL[i];
                                break;
                        }
                }
        }

        uint64_t bpl = global->bpl;
        uint64_t rows_bytes = bpl * global->rows;

        global->top -= global->top % bpl;

        uint64_t line = global->cur / bpl;
        uint64_t top_line = global->top / bpl;

        if ((line + 1 < top_line) or (line > top_line + global->rows)) {
                /* jump (go to, search): cursor line in the middle of screen */
                uint64_t half = global->rows / 2;
                global->top = ((line > half) ? line - half : 0) * bpl;
        } else if (global->cur < global->top) {
                global->top = line * bpl;
        } else if (global->cur >= global->top + rows_bytes) {
                global->top = (line - global->rows + 1) * bpl;
        }

        /* window must hold the whole screen after alignment */
        size_t need = rows_bytes + WIN_ALIGN;
        need = (need < WIN_MIN) ? WIN_MIN : need;

        if (need > global->win_cap) {
                uint8_t *win = realloc(global->win, need);
                if (win) {
                        global->win = win;
                        global->win_cap = need;
                        global->win_valid = false;
                }
        }

        if (global->win_cap >= rows_bytes + WIN_ALIGN) {
                uint64_t end = global->top + rows_bytes;
                end = (end > global->size) ? global->size : end;

                if (not global->win_valid or (global->top < global->win_off) or
                        (end > global->win_off + global->win_len)) {
                        load_window(global->top);
                }
        }
}

//==============================================================================
/**
 * @brief Draw text at position clipped to screen width.
 */
//==============================================================================
static void print_clip(int x, int y, uint16_t attr, const char *text)
{
        int cols = tui_cols(global->tui);
        if (x >= cols) {
                return;
        }

        tui_set_attr(global->tui, attr);
        tui_move(global->tui, x, y);

        for (; *text and (x < cols); text++, x++) {
                tui_putc(global->tui, (uint8_t)*text);
        }
}

//==============================================================================
/**
 * @brief Draw title bar.
 */
//==============================================================================
static void draw_title(void)
{
        int cols = tui_cols(global->tui);
        char *s = global->line;
        int ow = global->ow;

        tui_set_attr(global->tui, ATTR_BAR);
        tui_fill(global->tui, 0, 0, cols, 1, ' ');

        snprintf(s, INSPECT_LEN, " %s%s%s", global->name, global->readonly ? " [RO]" : "",
                global->device ? " [DEV]" : "");
        print_clip(0, 0, ATTR_BAR, s);

        int n = 0;
        uint64_t lo, hi;

        if (selection(&lo, &hi)) {
                n += snprintf(&s[n], INSPECT_LEN - n, "Sel %llu  ", (unsigned long long)(hi - lo + 1));
        }

        if (global->chg_n) {
                n += snprintf(&s[n], INSPECT_LEN - n, "Mod %u  ", (unsigned)global->chg_n);
        }

        snprintf(&s[n], INSPECT_LEN - n, "%0*llX / %0*llX ", ow, (unsigned long long)global->cur, ow,
                (unsigned long long)global->size);

        int len = strlen(s);
        int x = cols - len;
        int min_x = strlen(global->name) + 2;
        if (x < min_x) {
                x = min_x;
        }

        print_clip(x, 0, ATTR_BAR, s);
}

//==============================================================================
/**
 * @brief Draw data line.
 */
//==============================================================================
static void draw_line(int y, uint64_t lo_sel, uint64_t hi_sel, bool sel)
{
        int cols = tui_cols(global->tui);
        uint64_t off = global->top + (uint64_t)y * global->bpl;

        tui_set_attr(global->tui, ATTR_DATA);
        tui_fill(global->tui, 0, y + 1, cols, 1, ' ');

        if (off >= global->size) {
                return;
        }

        char buf[24];
        snprintf(buf, sizeof(buf), "%0*llX", global->ow, (unsigned long long)off);
        print_clip(0, y + 1, ATTR_OFFSET, buf);

        for (int i = 0; (i < global->bpl) and (off + i < global->size); i++) {
                uint64_t o = off + i;
                uint8_t chg;
                bool changed = chg_get(o, &chg);
                int val = changed ? chg : orig_byte(o);

                uint16_t attr = changed ? ATTR_CHANGED : ATTR_DATA;

                if (sel and (o >= lo_sel) and (o <= hi_sel)) {
                        attr = ATTR_SELECT;
                } else if (global->hl and (o >= global->hl_off) and (o < global->hl_off + global->hl_len)) {
                        attr = ATTR_FOUND;
                }

                uint16_t attr_hex = attr;
                uint16_t attr_asc = attr;

                if (o == global->cur) {
                        attr_hex = global->ascii ? (attr | TUI_UNDERLINE) : ATTR_CURSOR;
                        attr_asc = global->ascii ? ATTR_CURSOR : (attr | TUI_UNDERLINE);
                }

                if (val < 0) {
                        print_clip(hex_x(i), y + 1, attr_hex, "??");
                        print_clip(ascii_x(i), y + 1, attr_asc, "?");
                } else {
                        snprintf(buf, sizeof(buf), "%02X", val);
                        print_clip(hex_x(i), y + 1, attr_hex, buf);

                        buf[0] = ((val >= 0x20) and (val < 0x7F)) ? val : '.';
                        buf[1] = '\0';
                        print_clip(ascii_x(i), y + 1, attr_asc, buf);
                }
        }
}

//==============================================================================
/**
 * @brief Draw inspector line (values at cursor) or message.
 */
//==============================================================================
static void draw_inspector(int y)
{
        int cols = tui_cols(global->tui);

        tui_set_attr(global->tui, ATTR_DATA);
        tui_fill(global->tui, 0, y, cols, 1, ' ');

        if (global->msg[0]) {
                print_clip(1, y, ATTR_MSG, global->msg);
                return;
        }

        if (global->size == 0) {
                print_clip(1, y, ATTR_INSPECT, "Empty file");
                return;
        }

        uint8_t b[4];
        int n = 0;

        for (; (n < 4) and (global->cur + n < global->size); n++) {
                int v = get_byte(global->cur + n);
                if (v < 0) {
                        break;
                }

                b[n] = v;
        }

        char *s = global->line;
        int len = snprintf(s, INSPECT_LEN, "%s #%llu", global->big_endian ? "BE" : "LE",
                (unsigned long long)global->cur);

        if (n >= 1) {
                char bin[9];
                for (int i = 0; i < 8; i++) {
                        bin[i] = (b[0] & (0x80 >> i)) ? '1' : '0';
                }
                bin[8] = '\0';

                len += snprintf(&s[len], INSPECT_LEN - len, "  u8 %u  s8 %d  b %s", b[0], (int8_t)b[0], bin);
        }

        if (n >= 2) {
                uint16_t v = global->big_endian ? ((b[0] << 8) | b[1]) : ((b[1] << 8) | b[0]);
                len += snprintf(&s[len], INSPECT_LEN - len, "  u16 %u  s16 %d", v, (int16_t)v);
        }

        if (n >= 4) {
                uint32_t v;
                if (global->big_endian) {
                        v = ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
                } else {
                        v = ((uint32_t)b[3] << 24) | ((uint32_t)b[2] << 16) | ((uint32_t)b[1] << 8) | b[0];
                }

                float f;
                memcpy(&f, &v, sizeof(f));

                snprintf(&s[len], INSPECT_LEN - len, "  u32 %lu  s32 %ld  f32 %g", (unsigned long)v, (long)(int32_t)v,
                        (double)f);
        }

        print_clip(1, y, ATTR_INSPECT, s);
}

//==============================================================================
/**
 * @brief Draw function key bar.
 */
//==============================================================================
static void draw_keybar(int y)
{
        int cols = tui_cols(global->tui);
        int items = sizeof(KEYBAR) / sizeof(KEYBAR[0]);
        int w = cols / items;
        w = (w < 4) ? 4 : w;

        tui_set_attr(global->tui, ATTR_DATA);
        tui_fill(global->tui, 0, y, cols, 1, ' ');

        for (int i = 0; i < items; i++) {
                int x = i * w;
                if (x >= cols) {
                        break;
                }

                char num[4];
                snprintf(num, sizeof(num), "%d", i + 1);
                int nl = strlen(num);
                print_clip(x, y, ATTR_KEY, num);

                char label[16];
                snprintf(label, sizeof(label), "%-*.*s", w - nl, w - nl, KEYBAR[i]);
                print_clip(x + nl, y, ATTR_KEY_TEXT, label);
        }
}

//==============================================================================
/**
 * @brief Draw screen.
 */
//==============================================================================
static void draw(void)
{
        layout();

        uint64_t lo = 0, hi = 0;
        bool sel = selection(&lo, &hi);

        draw_title();

        for (int y = 0; y < global->rows; y++) {
                draw_line(y, lo, hi, sel);
        }

        int rows = tui_rows(global->tui);
        draw_inspector(rows - 2);
        draw_keybar(rows - 1);

        if (global->size > 0) {
                int i = (global->cur - global->top) % global->bpl;
                int y = (global->cur - global->top) / global->bpl + 1;
                int x = global->ascii ? ascii_x(i) : hex_x(i) + global->nib;
                tui_set_cursor(global->tui, (x < tui_cols(global->tui)) ? x : -1, y);
        } else {
                tui_set_cursor(global->tui, -1, 0);
        }
}

//==============================================================================
/**
 * @brief Move cursor by delta (clipped to file).
 */
//==============================================================================
static void move_by(int64_t delta)
{
        if (global->size == 0) {
                return;
        }

        if ((delta < 0) and ((uint64_t)-delta > global->cur)) {
                global->cur = 0;
        } else if ((delta > 0) and ((uint64_t)delta >= global->size - global->cur)) {
                global->cur = global->size - 1;
        } else {
                global->cur += delta;
        }

        global->nib = 0;
}

//==============================================================================
/**
 * @brief Ask for text in input box (initial content of global->input).
 */
//==============================================================================
static bool ask(const char *title, const char *prompt, char *buf, size_t size)
{
        bool ok = tui_inputbox(global->tui, title, prompt, buf, size);
        tui_redraw(global->tui);
        return ok and (buf[0] != '\0');
}

//==============================================================================
/**
 * @brief Ask yes/no question.
 */
//==============================================================================
static bool yesno(const char *title, const char *text)
{
        bool yes = tui_yesno(global->tui, title, text, false);
        tui_redraw(global->tui);
        return yes;
}

//==============================================================================
/**
 * @brief Write changes to file.
 *
 * @return true on success.
 */
//==============================================================================
static bool save(void)
{
        if (global->readonly) {
                set_msg("File is read-only");
                return false;
        }

        if (global->chg_n == 0) {
                set_msg("No changes");
                return true;
        }

        if (global->device) {
                snprintf(global->line, INSPECT_LEN, "Write %u changed bytes to device %s?", (unsigned)global->chg_n,
                        global->name);
                if (not yesno("Save", global->line)) {
                        return false;
                }
        }

        uint8_t buf[64];
        size_t i = 0;
        bool ok = true;

        while (ok and (i < global->chg_n)) {
                uint64_t start = global->chg_off[i];
                size_t n = 0;

                while ((i < global->chg_n) and (n < sizeof(buf)) and (global->chg_off[i] == start + n)) {
                        buf[n++] = global->chg_val[i++];
                }

                ok = (fseek(global->f, start, SEEK_SET) == 0) and (fwrite(buf, 1, n, global->f) == n);
        }

        if (ok and (fflush(global->f) != 0)) {
                ok = false;
        }

        clearerr(global->f);
        global->win_valid = false;

        if (not ok) {
                set_msg("Write error: %s", strerror(errno ? errno : EIO));
                return false;
        }

        set_msg("Wrote %u bytes", (unsigned)global->chg_n);
        chg_clear();
        return true;
}

//==============================================================================
/**
 * @brief Compare pattern with data.
 */
//==============================================================================
static bool pattern_match(const uint8_t *data)
{
        for (int i = 0; i < global->pat_len; i++) {
                if (not global->pat_any[i] and (data[i] != global->pat[i])) {
                        return false;
                }
        }

        return true;
}

//==============================================================================
/**
 * @brief Check if user pressed Esc (search abort).
 */
//==============================================================================
static bool abort_requested(void)
{
        int key;

        while ((key = tui_getkey(global->tui, 0)) != TUI_KEY_NONE) {
                if ((key == TUI_KEY_ESC) or (key == TUI_KEY_CTRL('C'))) {
                        return true;
                }
        }

        return false;
}

//==============================================================================
/**
 * @brief Search pattern from offset.
 *
 * @param from          first offset of match (forward) or last (backward)
 * @param forward       direction
 */
//==============================================================================
static void search(uint64_t from, bool forward)
{
        uint64_t plen = global->pat_len;

        if ((plen == 0) or (plen > global->size)) {
                set_msg("Not found");
                return;
        }

        size_t cap = SEARCH_CHUNK + PATTERN_MAX;
        uint8_t *buf = malloc(cap);
        if (not buf) {
                set_msg("Not enough memory");
                return;
        }

        if (global->size > 8 * SEARCH_CHUNK) {
                tui_infobox(global->tui, "Search", "Searching... (Esc aborts)");
        }

        bool found = false;
        bool aborted = false;
        bool rd_err = false;
        uint64_t at = 0;
        int chunks = 0;

        if (forward) {
                uint64_t pos = from;

                while (not found and not aborted and (pos <= global->size - plen)) {
                        uint64_t n = global->size - pos;
                        n = (n > cap) ? cap : n;

                        rd_err |= not read_data(pos, buf, n);

                        for (uint64_t i = 0; i + plen <= n; i++) {
                                if (pattern_match(&buf[i])) {
                                        found = true;
                                        at = pos + i;
                                        break;
                                }
                        }

                        pos += n - plen + 1;

                        if ((++chunks % ABORT_CHECK) == 0) {
                                aborted = abort_requested();
                        }
                }
        } else {
                /* end: exclusive end of data where match can be */
                uint64_t end = from + plen;
                end = (end > global->size) ? global->size : end;

                while (not found and not aborted and (end >= plen)) {
                        uint64_t lo = (end > cap) ? end - cap : 0;
                        uint64_t n = end - lo;

                        rd_err |= not read_data(lo, buf, n);

                        for (uint64_t i = n - plen + 1; i > 0; i--) {
                                if (pattern_match(&buf[i - 1])) {
                                        found = true;
                                        at = lo + i - 1;
                                        break;
                                }
                        }

                        if (lo == 0) {
                                break;
                        }

                        end = lo + plen - 1;

                        if ((++chunks % ABORT_CHECK) == 0) {
                                aborted = abort_requested();
                        }
                }
        }

        free(buf);
        tui_redraw(global->tui);

        if (found) {
                global->cur = at;
                global->nib = 0;
                global->hl = true;
                global->hl_off = at;
                global->hl_len = plen;
                set_msg("Found at 0x%llX%s", (unsigned long long)at, rd_err ? " (read errors)" : "");
        } else if (aborted) {
                set_msg("Search aborted");
        } else {
                set_msg("Not found%s", rd_err ? " (read errors)" : "");
        }
}

//==============================================================================
/**
 * @brief Search command: ask for pattern.
 */
//==============================================================================
static void cmd_search(void)
{
        if (not ask("Search", "Hex bytes (?? any byte) or \"text\":", global->search_input,
                    sizeof(global->search_input))) {
                return;
        }

        global->pat_len = parse_pattern(global->search_input, global->pat, global->pat_any, true);
        if (global->pat_len == 0) {
                set_msg("Invalid pattern");
                return;
        }

        search(global->cur, true);
}

//==============================================================================
/**
 * @brief Search next or previous match.
 */
//==============================================================================
static void cmd_search_next(bool forward)
{
        if (global->pat_len == 0) {
                cmd_search();
        } else if (forward) {
                if (global->cur + 1 < global->size) {
                        search(global->cur + 1, true);
                } else {
                        set_msg("Not found");
                }
        } else {
                if (global->cur > 0) {
                        search(global->cur - 1, false);
                } else {
                        set_msg("Not found");
                }
        }
}

//==============================================================================
/**
 * @brief Go to offset command.
 */
//==============================================================================
static void cmd_goto(void)
{
        global->input[0] = '\0';

        if (not ask("Go to", "Offset (hex, #decimal, +/- relative, end):", global->input, sizeof(global->input))) {
                return;
        }

        const char *s = global->input;
        while (*s == ' ') {
                s++;
        }

        if (strcmp(s, "end") == 0) {
                move_by(INT64_MAX);
                return;
        }

        int sign = 0;
        if ((*s == '+') or (*s == '-')) {
                sign = (*s == '+') ? 1 : -1;
                s++;
        }

        int base = 16;
        if (*s == '#') {
                base = 10;
                s++;
        }

        uint64_t val;
        if (not parse_u64(s, base, &val)) {
                set_msg("Invalid offset");
                return;
        }

        if (sign == 0) {
                if (val >= global->size) {
                        set_msg("Offset beyond end of file");
                        return;
                }

                global->cur = val;
                global->nib = 0;
        } else {
                val = (val > INT64_MAX) ? INT64_MAX : val;
                move_by(sign * (int64_t)val);
        }
}

//==============================================================================
/**
 * @brief Fill range directly in file (without undo).
 */
//==============================================================================
static void fill_direct(uint64_t lo, uint64_t len, const uint8_t *pat, int plen)
{
        if (global->chg_n) {
                set_msg("Range too big for undo: save changes first");
                return;
        }

        snprintf(global->line, INSPECT_LEN, "Range of %llu bytes is too big for undo. Write it directly to %s?",
                (unsigned long long)len, global->name);
        if (not yesno("Fill", global->line)) {
                return;
        }

        uint8_t *buf = malloc(SEARCH_CHUNK);
        if (not buf) {
                set_msg("Not enough memory");
                return;
        }

        tui_infobox(global->tui, "Fill", "Writing...");

        bool ok = fseek(global->f, lo, SEEK_SET) == 0;
        uint64_t done = 0;

        while (ok and (done < len)) {
                size_t n = (len - done > SEARCH_CHUNK) ? SEARCH_CHUNK : (size_t)(len - done);

                for (size_t i = 0; i < n; i++) {
                        buf[i] = pat[(done + i) % plen];
                }

                ok = fwrite(buf, 1, n, global->f) == n;
                done += n;
        }

        if (ok and (fflush(global->f) != 0)) {
                ok = false;
        }

        clearerr(global->f);
        free(buf);
        tui_redraw(global->tui);

        chg_clear();
        global->win_valid = false;
        global->mark = false;

        if (ok) {
                set_msg("Filled %llu bytes", (unsigned long long)len);
        } else {
                set_msg("Write error: %s", strerror(errno ? errno : EIO));
        }
}

//==============================================================================
/**
 * @brief Fill command.
 */
//==============================================================================
static void cmd_fill(void)
{
        uint64_t lo, hi;

        if (global->readonly) {
                set_msg("File is read-only");
                return;
        }

        if (not selection(&lo, &hi)) {
                set_msg("Mark range first (F3)");
                return;
        }

        global->input[0] = '\0';
        if (not ask("Fill", "Hex bytes or \"text\":", global->input, sizeof(global->input))) {
                return;
        }

        uint8_t pat[PATTERN_MAX];
        bool any[PATTERN_MAX];
        int plen = parse_pattern(global->input, pat, any, false);
        if (plen == 0) {
                set_msg("Invalid pattern");
                return;
        }

        uint64_t len = hi - lo + 1;

        if (len > UNDO_MAX) {
                fill_direct(lo, len, pat, plen);
                return;
        }

        global->group++;

        for (uint64_t i = 0; i < len; i++) {
                if (not set_byte(lo + i, pat[i % plen])) {
                        return;
                }
        }

        global->mark = false;
        set_msg("Filled %llu bytes", (unsigned long long)len);
}

//==============================================================================
/**
 * @brief Copy command.
 */
//==============================================================================
static void cmd_copy(void)
{
        uint64_t lo, hi;

        if (not selection(&lo, &hi)) {
                set_msg("Mark range first (F3)");
                return;
        }

        uint64_t len = hi - lo + 1;
        if (len > UNDO_MAX) {
                set_msg("Range too big (max %d bytes)", UNDO_MAX);
                return;
        }

        uint8_t *clip = realloc(global->clip, len);
        if (not clip) {
                set_msg("Not enough memory");
                return;
        }

        global->clip = clip;
        global->clip_len = len;

        bool ok = read_data(lo, clip, len);
        global->mark = false;
        set_msg("Copied %llu bytes%s", (unsigned long long)len, ok ? "" : " (read errors)");
}

//==============================================================================
/**
 * @brief Paste command (overwrite from cursor).
 */
//==============================================================================
static void cmd_paste(void)
{
        if (global->clip_len == 0) {
                set_msg("Clipboard is empty");
                return;
        }

        uint64_t n = global->size - global->cur;
        n = (n > global->clip_len) ? global->clip_len : n;

        global->group++;

        for (uint64_t i = 0; i < n; i++) {
                if (not set_byte(global->cur + i, global->clip[i])) {
                        return;
                }
        }

        set_msg("Pasted %llu bytes%s", (unsigned long long)n, (n < global->clip_len) ? " (truncated at end)" : "");
}

//==============================================================================
/**
 * @brief Restore original byte at cursor.
 */
//==============================================================================
static void cmd_restore(void)
{
        uint8_t val;

        if (chg_get(global->cur, &val)) {
                int orig = orig_byte(global->cur);
                if (orig >= 0) {
                        global->group++;
                        set_byte(global->cur, orig);
                } else {
                        set_msg("Original byte is not readable");
                }
        }

        global->nib = 0;
}

//==============================================================================
/**
 * @brief Quit command.
 */
//==============================================================================
static void cmd_quit(void)
{
        if (global->chg_n == 0) {
                global->quit = true;
                return;
        }

        static const char *const BUTTONS[] = {"Save", "Discard", "Cancel"};
        int sel = tui_question(global->tui, "Quit", "File is modified. Save changes?", BUTTONS, 3, 2, false);
        tui_redraw(global->tui);

        if (sel == 0) {
                global->quit = save();
        } else if (sel == 1) {
                global->quit = true;
        }
}

//==============================================================================
/**
 * @brief Edit byte at cursor by typed character.
 */
//==============================================================================
static void edit_key(int key)
{
        if (global->size == 0) {
                return;
        }

        if (global->ascii) {
                if ((key < 0x20) or (key >= 0x7F)) {
                        return;
                }

                global->group++;
                if (set_byte(global->cur, key)) {
                        move_by(1);
                }

                return;
        }

        int d = hex_digit(key);
        if (d < 0) {
                return;
        }

        int v = get_byte(global->cur);
        v = (v < 0) ? 0 : v;

        uint8_t val = global->nib ? ((v & 0xF0) | d) : ((d << 4) | (v & 0x0F));

        /* both nibbles of byte are one undo step */
        if (global->nib == 0) {
                global->group++;
        }

        if (not set_byte(global->cur, val)) {
                return;
        }

        if (global->nib == 0) {
                global->nib = 1;
        } else if (global->cur + 1 < global->size) {
                move_by(1);
        } else {
                global->nib = 0;
        }
}

//==============================================================================
/**
 * @brief Handle key.
 */
//==============================================================================
static void handle_key(int key)
{
        int64_t page = (int64_t)global->bpl * global->rows;
        bool keep_hl = false;

        switch (key) {
        case TUI_KEY_UP:
                if (global->cur >= (uint64_t)global->bpl) {
                        move_by(-global->bpl);
                }
                break;

        case TUI_KEY_DOWN:
                if (global->size - global->cur > (uint64_t)global->bpl) {
                        move_by(global->bpl);
                }
                break;

        case TUI_KEY_LEFT:
        case TUI_KEY_BACKSPACE:
        case TUI_KEY_CTRL('H'):
                move_by(-1);
                break;

        case TUI_KEY_RIGHT:
                move_by(1);
                break;

        case TUI_KEY_PGUP:
                global->top = (global->top > (uint64_t)page) ? global->top - page : 0;
                move_by(-page);
                break;

        case TUI_KEY_PGDN:
                if (global->size - global->cur > (uint64_t)page) {
                        global->top += page;
                }
                move_by(page);
                break;

        case TUI_KEY_HOME:
                move_by(-(int64_t)(global->cur % global->bpl));
                break;

        case TUI_KEY_END:
                move_by(global->bpl - 1 - (int64_t)(global->cur % global->bpl));
                break;

        case TUI_MOD_CTRL | TUI_KEY_HOME:
        case TUI_MOD_ALT | '\\':
                move_by(INT64_MIN + 1);
                break;

        case TUI_MOD_CTRL | TUI_KEY_END:
        case TUI_MOD_ALT | '/':
                move_by(INT64_MAX);
                break;

        case TUI_KEY_TAB:
        case TUI_KEY_SHIFT_TAB:
                global->ascii = not global->ascii;
                global->nib = 0;
                keep_hl = true;
                break;

        case TUI_KEY_DELETE:
        case TUI_KEY_CTRL('D'):
                cmd_restore();
                break;

        case TUI_KEY_CTRL('Z'):
        case TUI_MOD_ALT | 'u':
        case TUI_MOD_ALT | 'U':
                undo();
                break;

        case TUI_KEY_F(1):
                tui_msgbox(global->tui, "Help", HELP_TEXT, false);
                tui_redraw(global->tui);
                break;

        case TUI_KEY_F(2):
        case TUI_KEY_CTRL('S'):
                save();
                break;

        case TUI_KEY_F(3):
        case TUI_KEY_CTRL('B'):
                global->mark = not global->mark;
                global->mark_off = global->cur;
                break;

        case TUI_KEY_ESC:
                global->mark = false;
                global->nib = 0;
                break;

        case TUI_KEY_F(4):
        case TUI_MOD_ALT | 'f':
        case TUI_MOD_ALT | 'F':
                cmd_fill();
                break;

        case TUI_KEY_F(5):
        case TUI_MOD_ALT | 'c':
        case TUI_MOD_ALT | 'C':
                cmd_copy();
                break;

        case TUI_KEY_F(6):
        case TUI_MOD_ALT | 'v':
        case TUI_MOD_ALT | 'V':
                cmd_paste();
                break;

        case TUI_KEY_F(7):
        case TUI_KEY_CTRL('W'):
                cmd_search();
                keep_hl = true;
                break;

        case TUI_MOD_SHIFT | TUI_KEY_F(7):
        case TUI_KEY_CTRL('N'):
                cmd_search_next(true);
                keep_hl = true;
                break;

        case TUI_KEY_CTRL('P'):
                cmd_search_next(false);
                keep_hl = true;
                break;

        case TUI_KEY_F(8):
        case TUI_KEY_CTRL('G'):
                cmd_goto();
                break;

        case TUI_KEY_F(9):
                global->big_endian = not global->big_endian;
                keep_hl = true;
                break;

        case TUI_KEY_F(10):
        case TUI_KEY_CTRL('X'):
        case TUI_KEY_CTRL('Q'):
                cmd_quit();
                break;

        case TUI_KEY_CTRL('L'):
                tui_redraw(global->tui);
                keep_hl = true;
                break;

        case TUI_KEY_RESIZE:
                keep_hl = true;
                break;

        default:
                if (TUI_KEY_MODS(key) == 0) {
                        edit_key(key);
                } else if ((TUI_KEY_MODS(key) == TUI_MOD_ALT) and (TUI_KEY_CODE(key) != TUI_KEY_ESC)) {
                        /* Esc and next key pressed before Esc+digit timeout: Esc cancels mark, key works */
                        global->mark = false;
                        global->nib = 0;
                        handle_key(TUI_KEY_CODE(key));
                        return;
                }
                break;
        }

        if (not keep_hl) {
                global->hl = false;
        }
}

//==============================================================================
/**
 * @brief Open file and determine its size.
 *
 * @return 0 on success, otherwise errno value.
 */
//==============================================================================
static int open_file(const char *name, uint64_t size)
{
        struct stat st;

        if (stat(name, &st) != 0) {
                return errno ? errno : ENOENT;
        }

        if (S_ISDIR(st.st_mode)) {
                return EISDIR;
        }

        global->device = S_ISBLK(st.st_mode) or S_ISCHR(st.st_mode);

        if (not global->readonly) {
                global->f = fopen(name, "r+");
                if (not global->f) {
                        global->readonly = true;
                        set_msg("Opened read-only");
                }
        }

        if (not global->f) {
                global->f = fopen(name, "r");
                if (not global->f) {
                        return errno ? errno : EIO;
                }
        }

        /* own window buffer is used, stream buffer is not needed */
        setvbuf(global->f, NULL, _IONBF, 0);

        if (size == 0) {
                size = st.st_size;
        }

        if ((size == 0) and global->device) {
                if (fseek(global->f, 0, SEEK_END) == 0) {
                        int64_t pos = ftell(global->f);
                        size = (pos > 0) ? (uint64_t)pos : 0;
                }

                clearerr(global->f);
        }

        global->size = size;

        int ow = 8;
        while ((ow < 16) and (size > 0) and (((size - 1) >> (4 * ow)) != 0)) {
                ow++;
        }

        global->ow = ow;

        return 0;
}

//==============================================================================
/**
 * @brief Program main function
 */
//==============================================================================
int main(int argc, char *argv[])
{
        const char *file = NULL;
        uint64_t size = 0;
        uint64_t start = 0;

        for (int i = 1; i < argc; i++) {
                const char *arg = argv[i];

                if ((strcmp(arg, "-r") == 0) or (strcmp(arg, "--readonly") == 0)) {
                        global->readonly = true;

                } else if (((strcmp(arg, "-w") == 0) or (strcmp(arg, "-s") == 0) or (strcmp(arg, "-o") == 0)) and
                        (i + 1 < argc)) {
                        uint64_t val;
                        if (not parse_u64(argv[++i], 0, &val)) {
                                fprintf(stderr, "%s: invalid number '%s'\n", argv[0], argv[i]);
                                return EXIT_FAILURE;
                        }

                        if (arg[1] == 'w') {
                                if ((val != 4) and (val != 8) and (val != 16) and (val != 32)) {
                                        fprintf(stderr, "%s: bytes per line must be 4, 8, 16 or 32\n", argv[0]);
                                        return EXIT_FAILURE;
                                }

                                global->bpl_force = val;
                        } else if (arg[1] == 's') {
                                size = val;
                        } else {
                                start = val;
                        }

                } else if ((strcmp(arg, "-h") == 0) or (strcmp(arg, "--help") == 0)) {
                        printf("Usage: %s [OPTIONS] FILE\n", argv[0]);
                        printf("Hexadecimal file editor (overwrite mode, file size is not changed).\n");
                        printf("  -r, --readonly   open file read-only\n");
                        printf("  -w N             bytes per line: 4, 8, 16 or 32 (default: fit to screen)\n");
                        printf("  -s SIZE          size of file or device (when it is not known)\n");
                        printf("  -o OFFSET        start at offset\n");
                        printf("Numbers are decimal or hexadecimal with 0x prefix. F1 in the editor shows keys.\n");
                        return EXIT_SUCCESS;

                } else if ((arg[0] == '-') and (arg[1] != '\0')) {
                        fprintf(stderr, "%s: unknown option '%s'\n", argv[0], arg);
                        return EXIT_FAILURE;

                } else {
                        file = arg;
                }
        }

        if (not file) {
                fprintf(stderr, "Usage: %s [-r] [-w N] [-s SIZE] [-o OFFSET] FILE\n", argv[0]);
                return EXIT_FAILURE;
        }

        global->name = file;

        int err = open_file(file, size);
        if (err) {
                fprintf(stderr, "%s: %s: %s\n", argv[0], file, strerror(err));
                return EXIT_FAILURE;
        }

        if (global->size == 0) {
                set_msg("Empty file (use -s SIZE for devices of unknown size)");
        }

        global->cur = (start < global->size) ? start : (global->size ? global->size - 1 : 0);

        global->tui = tui_init();
        if (not global->tui) {
                perror(argv[0]);
                err = 1;
        }

        while (not err and not global->quit) {
                draw();
                tui_refresh(global->tui);

                int key = tui_getkey(global->tui, -1);
                if (key == TUI_KEY_NONE) {
                        break; /* input error (stream closed) */
                }

                global->msg[0] = '\0';

                handle_key(key);
        }

        tui_deinit(global->tui);

        fclose(global->f);
        free(global->win);
        free(global->chg_off);
        free(global->chg_val);
        free(global->undo);
        free(global->clip);

        return err ? EXIT_FAILURE : EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
