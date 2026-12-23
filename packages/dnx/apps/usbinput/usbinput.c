/*==============================================================================
@file   usbinput.c

@author Daniel Zorychta

@brief  Events of USB keyboard, mouse and gamepad (USBH driver)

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
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <dnx/misc.h>
#include <dnx/os.h>
#include <dnx/thread.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define ETX     0x03 /* Ctrl+C */
#define POLL_MS 10

/*==============================================================================
  Local types, enums definitions
==============================================================================*/

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        union {
                USBH_keyboard_event_t key;
                USBH_mouse_event_t mouse;
                USBH_gamepad_state_t pad;
                char character;
        } event;
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(usbinput, STACK_SIZE_1K);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  Print help.
 *
 * @param  name         program name
 */
//==============================================================================
static void print_help(const char *name)
{
        printf("Usage: %s <-k|-t|-m|-g> <device> [number of events]\n", name);
        printf("Program shows events of USB devices (USBH driver), Ctrl+C - exit.\n");
        printf("  -k    keyboard: modprobe -i USBH 0 17 /dev/usbkbd\n");
        printf("  -t    characters of keyboard\n");
        printf("  -m    mouse:    modprobe -i USBH 0 18 /dev/usbmouse\n");
        printf("  -g    gamepad:  modprobe -i USBH 0 19 /dev/usbpad0\n");
}

//==============================================================================
/**
 * @brief  Print event of keyboard.
 *
 * @param  event        event
 */
//==============================================================================
static void print_key(const USBH_keyboard_event_t *event)
{
        printf("key %02X modifiers %02X locks %02X %s\n", event->key, event->modifiers, event->locks,
                event->pressed ? "pressed" : "released");
}

//==============================================================================
/**
 * @brief  Print event of mouse.
 *
 * @param  event        event
 */
//==============================================================================
static void print_mouse(const USBH_mouse_event_t *event)
{
        printf("move %d %d wheel %d %d buttons %02X\n", event->x, event->y, event->wheel, event->pan, event->buttons);
}

//==============================================================================
/**
 * @brief  Print state of gamepad.
 *
 * @param  state        state
 */
//==============================================================================
static void print_gamepad(const USBH_gamepad_state_t *state)
{
        if (not state->connected) {
                printf("not connected\n");
                return;
        }

        printf("axes");
        for (size_t i = 0; i < ARRAY_SIZE(state->axis); i++) {
                printf(" %6d", state->axis[i]);
        }

        printf("  hat %s%s%s%s%s  buttons", (state->hat == 0) ? "-" : "", (state->hat & USBH_GAMEPAD_HAT__UP) ? "U" : "",
                (state->hat & USBH_GAMEPAD_HAT__DOWN) ? "D" : "", (state->hat & USBH_GAMEPAD_HAT__LEFT) ? "L" : "",
                (state->hat & USBH_GAMEPAD_HAT__RIGHT) ? "R" : "");

        for (int i = 0; i < 32; i++) {
                if (state->buttons & (1UL << i)) {
                        printf(" %d", i + 1);
                }
        }

        printf("\n");
}

//==============================================================================
/**
 * @brief  Print character of keyboard, control characters as ^X.
 *
 * @param  c            character
 */
//==============================================================================
static void print_character(char c)
{
        if (c == '\r') {
                printf("^M\n");
        } else if ((unsigned char)c < ' ') {
                printf("^%c", c + '@');
        } else if (c == 0x7F) {
                printf("^?");
        } else {
                putchar(c);
        }
}

//==============================================================================
/**
 * @brief  Check if the program should be finished: Ctrl+C (programs started in the
 *         background have no stdin) or kill.
 *
 * @return If the program should be finished then true is returned.
 */
//==============================================================================
static bool is_interrupted(void)
{
        if (process_is_terminate_requested()) {
                return true;
        }

        if (not stdin) {
                return false;
        }

        clearerr(stdin);
        return getchar() == ETX;
}

//==============================================================================
/**
 * @brief  Program main function.
 *
 * @param  argc         argument count
 * @param  argv         arguments
 *
 * @return Exit status.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        const char kind = ((argc >= 3) and (argv[1][0] == '-') and (strlen(argv[1]) == 2)) ? argv[1][1] : '\0';
        const size_t size = (kind == 'k') ? sizeof(global->event.key)
                : (kind == 't')           ? sizeof(global->event.character)
                : (kind == 'm')           ? sizeof(global->event.mouse)
                : (kind == 'g')           ? sizeof(global->event.pad)
                                          : 0;

        if ((size == 0) or (argc > 4)) {
                print_help(argv[0]);
                return EXIT_FAILURE;
        }

        const int count = (argc == 4) ? atoi(argv[3]) : 0;

        int fd = open(argv[2], O_RDONLY);
        if (fd < 0) {
                perror(argv[2]);
                return EXIT_FAILURE;
        }

        /* mode of keyboard is changed only for the time of the program */
        const bool keyboard = (kind == 'k') or (kind == 't');
        USBH_keyboard_config_t cfg;

        if (keyboard) {
                int err = ioctl(fd, IOCTL_USBH__GET_KEYBOARD_CONFIG, &cfg);
                if (not err) {
                        USBH_keyboard_config_t new_cfg = cfg;
                        new_cfg.mode = (kind == 'k') ? USBH_KEYBOARD_MODE__EVENT : USBH_KEYBOARD_MODE__TEXT;
                        err = ioctl(fd, IOCTL_USBH__SET_KEYBOARD_CONFIG, &new_cfg);
                }

                if (err) {
                        perror(argv[2]);
                        close(fd);
                        return EXIT_FAILURE;
                }
        }

        ioctl(fd, IOCTL_VFS__NON_BLOCKING_RD_MODE);
        if (stdin) {
                ioctl(fileno(stdin), IOCTL_VFS__NON_BLOCKING_RD_MODE);
        }

        int status = EXIT_SUCCESS;
        int events = 0;

        while (((count == 0) or (events < count)) and not is_interrupted()) {
                ssize_t n = read(fd, &global->event, size);

                if ((n < 0) and (errno != EAGAIN)) {
                        perror(argv[2]);
                        status = EXIT_FAILURE;
                        break;
                }

                if (n != (ssize_t)size) {
                        msleep(POLL_MS);
                        continue;
                }

                if (kind == 'k') {
                        print_key(&global->event.key);
                } else if (kind == 't') {
                        print_character(global->event.character);
                } else if (kind == 'm') {
                        print_mouse(&global->event.mouse);
                } else {
                        print_gamepad(&global->event.pad);
                }

                fflush(stdout);
                events++;
        }

        if (stdin) {
                clearerr(stdin);
                ioctl(fileno(stdin), IOCTL_VFS__DEFAULT_RD_MODE);
        }

        if (keyboard) {
                ioctl(fd, IOCTL_USBH__SET_KEYBOARD_CONFIG, &cfg);
        }

        close(fd);

        return status;
}

/*==============================================================================
  End of file
==============================================================================*/
