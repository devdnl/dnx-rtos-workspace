/*==============================================================================
@file   usbdevkbd.c

@author Daniel Zorychta

@brief  USB keyboard example: keys of the terminal or text are typed on the
        host (US layout), LEDs of the host are shown.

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
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <dnx/os.h>
#include <dnx/misc.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define DEFAULT_PATH   "/dev/usbhid0"
#define EXIT_KEY       0x18 /* Ctrl+X */
#define ESC            0x1B
#define KEY_BUF_LEN    16
#define SEQ_TIMEOUT_MS 50
#define POLL_MS        10

/* key codes (HID usage page 0x07) */
#define KEY_A         0x04
#define KEY_1         0x1E
#define KEY_ENTER     0x28
#define KEY_ESC       0x29
#define KEY_BACKSPACE 0x2A
#define KEY_TAB       0x2B
#define KEY_SPACE     0x2C
#define KEY_F1        0x3A
#define KEY_INSERT    0x49
#define KEY_HOME      0x4A
#define KEY_PAGE_UP   0x4B
#define KEY_DELETE    0x4C
#define KEY_END       0x4D
#define KEY_PAGE_DOWN 0x4E
#define KEY_RIGHT     0x4F
#define KEY_LEFT      0x50
#define KEY_DOWN      0x51
#define KEY_UP        0x52

#define S(key) ((key) | 0x100)

#define CTRL  USBD_HID_KEYBOARD_MOD__LEFT_CTRL
#define SHIFT USBD_HID_KEYBOARD_MOD__LEFT_SHIFT
#define ALT   USBD_HID_KEYBOARD_MOD__LEFT_ALT

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
typedef struct {
        char c;
        u16_t key; /* bit 8: Shift */
} punct_key_t;

typedef struct {
        const char *seq;
        u8_t modifier;
        u8_t key;
} key_seq_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        int fd;
        int leds;       /* LEDs set by the host */
        int leds_shown; /* LEDs printed on the terminal */
        bool error_shown;
        char key[KEY_BUF_LEN];
};

/* punctuation of US layout, S(): key with Shift */
static const punct_key_t PUNCT[] = {
        {' ', KEY_SPACE},
        {'!', S(0x1E)},
        {'"', S(0x34)},
        {'#', S(0x20)},
        {'$', S(0x21)},
        {'%', S(0x22)},
        {'&', S(0x24)},
        {'\'', 0x34},
        {'(', S(0x26)},
        {')', S(0x27)},
        {'*', S(0x25)},
        {'+', S(0x2E)},
        {',', 0x36},
        {'-', 0x2D},
        {'.', 0x37},
        {'/', 0x38},
        {':', S(0x33)},
        {';', 0x33},
        {'<', S(0x36)},
        {'=', 0x2E},
        {'>', S(0x37)},
        {'?', S(0x38)},
        {'@', S(0x1F)},
        {'[', 0x2F},
        {'\\', 0x31},
        {']', 0x30},
        {'^', S(0x23)},
        {'_', S(0x2D)},
        {'`', 0x35},
        {'{', S(0x2F)},
        {'|', S(0x31)},
        {'}', S(0x30)},
        {'~', S(0x35)},
};

/* sequences of terminal (VT100/xterm, PuTTY, Linux console) */
static const key_seq_t KEY_SEQ[] = {
        {"\033[A", 0, KEY_UP},
        {"\033[B", 0, KEY_DOWN},
        {"\033[C", 0, KEY_RIGHT},
        {"\033[D", 0, KEY_LEFT},
        {"\033OA", 0, KEY_UP},
        {"\033OB", 0, KEY_DOWN},
        {"\033OC", 0, KEY_RIGHT},
        {"\033OD", 0, KEY_LEFT},
        {"\033[H", 0, KEY_HOME},
        {"\033OH", 0, KEY_HOME},
        {"\033[1~", 0, KEY_HOME},
        {"\033[7~", 0, KEY_HOME},
        {"\033[F", 0, KEY_END},
        {"\033OF", 0, KEY_END},
        {"\033[4~", 0, KEY_END},
        {"\033[8~", 0, KEY_END},
        {"\033[2~", 0, KEY_INSERT},
        {"\033[3~", 0, KEY_DELETE},
        {"\033[5~", 0, KEY_PAGE_UP},
        {"\033[6~", 0, KEY_PAGE_DOWN},
        {"\033OP", 0, KEY_F1},
        {"\033OQ", 0, KEY_F1 + 1},
        {"\033OR", 0, KEY_F1 + 2},
        {"\033OS", 0, KEY_F1 + 3},
        {"\033[11~", 0, KEY_F1},
        {"\033[12~", 0, KEY_F1 + 1},
        {"\033[13~", 0, KEY_F1 + 2},
        {"\033[14~", 0, KEY_F1 + 3},
        {"\033[15~", 0, KEY_F1 + 4},
        {"\033[16~", 0, KEY_F1 + 4},
        {"\033[17~", 0, KEY_F1 + 5},
        {"\033[18~", 0, KEY_F1 + 6},
        {"\033[19~", 0, KEY_F1 + 7},
        {"\033[20~", 0, KEY_F1 + 8},
        {"\033[21~", 0, KEY_F1 + 9},
        {"\033[23~", 0, KEY_F1 + 10},
        {"\033[24~", 0, KEY_F1 + 11},
        {"\033[[A", 0, KEY_F1},
        {"\033[[B", 0, KEY_F1 + 1},
        {"\033[[C", 0, KEY_F1 + 2},
        {"\033[[D", 0, KEY_F1 + 3},
        {"\033[[E", 0, KEY_F1 + 4},
        {"\033[1;5A", CTRL, KEY_UP},
        {"\033[1;5B", CTRL, KEY_DOWN},
        {"\033[1;5C", CTRL, KEY_RIGHT},
        {"\033[1;5D", CTRL, KEY_LEFT},
        {"\033[1;2A", SHIFT, KEY_UP},
        {"\033[1;2B", SHIFT, KEY_DOWN},
        {"\033[1;2C", SHIFT, KEY_RIGHT},
        {"\033[1;2D", SHIFT, KEY_LEFT},
        {"\033[Z", SHIFT, KEY_TAB},
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(usbdevkbd, STACK_DEPTH_LOW);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief Print help.
 *
 * @param name          program name
 */
//==============================================================================
static void print_help(const char *name)
{
        printf("Usage: %s [-s <text>] [HID device]\n", name);
        printf("Program types keys of the terminal on the host by USB keyboard (default %s).\n",
                DEFAULT_PATH);
        printf("US layout is used on the host, LEDs of the host are shown, Ctrl+X exits.\n");
        printf("  -s <text>   text is typed and the program exits (\\n Enter, \\t Tab, \\b Backspace,\n");
        printf("              \\e Esc, \\\\ backslash)\n");
        printf("Device: modprobe -i USBD 0 0 /dev/usbd -c hid0=keyboard\n");
        printf("        modprobe -i USBD 0 17 %s\n", DEFAULT_PATH);
}

//==============================================================================
/**
 * @brief Read LEDs set by the host.
 *
 * @param show          print new state
 */
//==============================================================================
static void leds_update(bool show)
{
        u8_t leds = 0;

        if (ioctl(global->fd, IOCTL_USBD__GET_KEYBOARD_LEDS, &leds) == 0) {
                global->leds = leds;
        }

        leds = global->leds;

        if (show and (leds != global->leds_shown)) {
                global->leds_shown = leds;
                printf("LEDs:%s%s%s%s\r\n", (leds & USBD_HID_KEYBOARD_LED__NUM_LOCK) ? " Num Lock" : "",
                        (leds & USBD_HID_KEYBOARD_LED__CAPS_LOCK) ? " Caps Lock" : "",
                        (leds & USBD_HID_KEYBOARD_LED__SCROLL_LOCK) ? " Scroll Lock" : "",
                        (leds == 0) ? " off" : "");
        }
}

//==============================================================================
/**
 * @brief Type key: pressed and released key are sent.
 *
 * @param modifier      modifier keys
 * @param key           key code
 *
 * @return true on success.
 */
//==============================================================================
static bool type_key(u8_t modifier, u8_t key)
{
        USBD_HID_keyboard_report_t report;
        memset(&report, 0, sizeof(report));
        report.modifier = modifier;
        report.key[0] = key;

        bool ok = write(global->fd, &report, sizeof(report)) == sizeof(report);

        memset(&report, 0, sizeof(report));
        ok = ok and (write(global->fd, &report, sizeof(report)) == sizeof(report));

        if (not ok and not global->error_shown) {
                perror("report (keyboard used by the host?)");
                global->error_shown = true;
        }

        return ok;
}

//==============================================================================
/**
 * @brief Type character (ASCII). Letters are corrected when Caps Lock is on,
 *        to get the same text on the host.
 *
 * @param c             character
 * @param modifier      additional modifier keys (Alt)
 *
 * @return true on success, false when character is not known.
 */
//==============================================================================
static bool type_char(int c, u8_t modifier)
{
        u8_t key = 0;

        if ((c >= 'a') and (c <= 'z')) {
                key = KEY_A + (c - 'a');

        } else if ((c >= 'A') and (c <= 'Z')) {
                key = KEY_A + (c - 'A');
                modifier |= SHIFT;

        } else if ((c >= '1') and (c <= '9')) {
                key = KEY_1 + (c - '1');

        } else if (c == '0') {
                key = KEY_1 + 9;

        } else if ((c == '\r') or (c == '\n')) {
                key = KEY_ENTER;

        } else if (c == '\t') {
                key = KEY_TAB;

        } else if ((c == 0x7F) or (c == '\b')) {
                key = KEY_BACKSPACE;

        } else if (c == ESC) {
                key = KEY_ESC;

        } else if ((c >= 0x01) and (c <= 0x1A)) {
                key = KEY_A + (c - 0x01); /* Ctrl+letter */
                modifier |= CTRL;

        } else {
                for (size_t i = 0; i < ARRAY_SIZE(PUNCT); i++) {
                        if (PUNCT[i].c == c) {
                                key = PUNCT[i].key & 0xFF;
                                modifier |= (PUNCT[i].key & 0x100) ? SHIFT : 0;
                                break;
                        }
                }

                if (key == 0) {
                        return false;
                }
        }

        if ((key >= KEY_A) and (key < KEY_1) and not(modifier & CTRL) and
                (global->leds & USBD_HID_KEYBOARD_LED__CAPS_LOCK)) {
                modifier ^= SHIFT;
        }

        type_key(modifier, key);

        return true;
}

//==============================================================================
/**
 * @brief Type text with escape sequences.
 *
 * @param text          text
 *
 * @return true on success.
 */
//==============================================================================
static bool type_text(const char *text)
{
        for (const char *p = text; *p; p++) {
                int c = (u8_t)*p;

                if ((c == '\\') and p[1]) {
                        p++;
                        switch (*p) {
                        case 'n':
                                c = '\n';
                                break;
                        case 't':
                                c = '\t';
                                break;
                        case 'b':
                                c = '\b';
                                break;
                        case 'e':
                                c = ESC;
                                break;
                        default:
                                c = (u8_t)*p;
                                break;
                        }
                }

                if (not type_char(c, 0)) {
                        fprintf(stderr, "Character 0x%02X not in US layout\n", c);
                }

                if (global->error_shown) {
                        return false;
                }
        }

        return true;
}

//==============================================================================
/**
 * @brief Check if buffer contains complete key (byte or escape sequence).
 *
 * @param buf           buffer
 * @param len           number of bytes in buffer
 *
 * @return true if key is complete, false if more bytes are expected.
 */
//==============================================================================
static bool is_sequence_complete(const char *buf, size_t len)
{
        if (len == 0) {
                return false;
        }

        if (buf[0] != ESC) {
                u8_t c = buf[0];
                size_t n = (c >= 0xF0) ? 4 : (c >= 0xE0) ? 3 : (c >= 0xC0) ? 2 : 1; /* UTF-8 */
                return len >= n;
        }

        if (len == 1) {
                return false; /* lone Esc is recognized by timeout */
        }

        if (buf[1] == 'O') {
                return len >= 3;
        }

        if (buf[1] != '[') {
                return true; /* Alt+key */
        }

        if ((len >= 3) and (buf[2] == '[')) {
                return len >= 4;
        }

        for (size_t i = 2; i < len; i++) {
                if ((buf[i] >= 0x40) and (buf[i] <= 0x7E)) {
                        return true;
                }
        }

        return false;
}

//==============================================================================
/**
 * @brief Read key of the terminal (stdin in non-blocking mode).
 *
 * @return Number of bytes of the key, 0 if no key.
 */
//==============================================================================
static size_t read_key(void)
{
        char *buf = global->key;

        if (read(fileno(stdin), buf, 1) != 1) {
                return 0;
        }

        size_t len = 1;
        clock_t tref = get_uptime_ms();

        while ((len < KEY_BUF_LEN) and not is_sequence_complete(buf, len) and
                ((get_uptime_ms() - tref) < SEQ_TIMEOUT_MS)) {
                if (read(fileno(stdin), &buf[len], 1) == 1) {
                        len++;
                } else {
                        msleep(1);
                }
        }

        return len;
}

//==============================================================================
/**
 * @brief Type key of the terminal.
 *
 * @param buf           bytes of the key
 * @param len           number of bytes
 */
//==============================================================================
static void type_terminal_key(const char *buf, size_t len)
{
        for (size_t i = 0; i < ARRAY_SIZE(KEY_SEQ); i++) {
                if ((strlen(KEY_SEQ[i].seq) == len) and (memcmp(KEY_SEQ[i].seq, buf, len) == 0)) {
                        type_key(KEY_SEQ[i].modifier, KEY_SEQ[i].key);
                        return;
                }
        }

        bool known = false;

        if (len == 1) {
                known = type_char((u8_t)buf[0], 0);

        } else if ((len == 2) and (buf[0] == ESC)) {
                known = type_char((u8_t)buf[1], ALT);
        }

        if (not known) {
                printf("Key not in US layout\r\n");
        }
}

//==============================================================================
/**
 * @brief Program main function
 */
//==============================================================================
int main(int argc, char *argv[])
{
        const char *path = NULL;
        const char *text = NULL;

        for (int i = 1; i < argc; i++) {
                if ((strcmp(argv[i], "-s") == 0) and (i + 1 < argc)) {
                        text = argv[++i];

                } else if ((argv[i][0] != '-') and not path) {
                        path = argv[i];

                } else {
                        print_help(argv[0]);
                        return EXIT_FAILURE;
                }
        }

        if (not path) {
                path = DEFAULT_PATH;
        }

        global->fd = open(path, O_RDWR);
        if (global->fd < 0) {
                perror(path);
                return EXIT_FAILURE;
        }

        leds_update(false);

        int status = EXIT_SUCCESS;

        if (text) {
                status = type_text(text) ? EXIT_SUCCESS : EXIT_FAILURE;

        } else if (ioctl(fileno(stdin), IOCTL_TTY__RAW_MODE_ON) != 0) {
                perror("Raw mode is not available (stdin is not a terminal?)");
                status = EXIT_FAILURE;

        } else {
                printf("Keys are typed on the host (US layout), Ctrl+X exits.\r\n");
                global->leds_shown = -1;

                ioctl(fileno(stdin), IOCTL_VFS__NON_BLOCKING_RD_MODE);

                for (;;) {
                        leds_update(true);

                        size_t len = read_key();
                        if (len == 0) {
                                msleep(POLL_MS);
                                continue;
                        }

                        if ((len == 1) and (global->key[0] == EXIT_KEY)) {
                                break;
                        }

                        type_terminal_key(global->key, len);
                }

                ioctl(fileno(stdin), IOCTL_VFS__DEFAULT_RD_MODE);
                ioctl(fileno(stdin), IOCTL_TTY__RAW_MODE_OFF);
        }

        close(global->fd);

        return status;
}

/*==============================================================================
  End of file
==============================================================================*/
