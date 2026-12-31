/*==============================================================================
@file    pwmtest.c

@author  

@brief   ioctl requests of PWM driver in simulator. Program is started by
         sim-env/tests/pwm.lua, which checks settings of the channel seen by the
         board after the program (50 Hz, duty 75 / 1000).

        MIT License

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
#include <errno.h>
#include <iso646.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        unsigned failed;
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(pwmtest, STACK_DEPTH_LOW);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  Count and print failed check.
 *
 * @param  ok           check result
 * @param  name         check name
 */
//==============================================================================
static void check(bool ok, const char *name)
{
        if (not ok) {
                global->failed++;
                printf("FAILED: %s\n", name);
        }
}

//==============================================================================
/**
 * @brief  Check that request fails and errno is EINVAL.
 *
 * @param  fd           file descriptor of device
 * @param  request      request
 * @param  arg          request argument
 *
 * @return true when request is refused with EINVAL.
 */
//==============================================================================
static bool refused(int fd, int request, const void *arg)
{
        errno = 0;
        return (ioctl(fd, request, arg) == -1) and (errno == EINVAL);
}

//==============================================================================
/**
 * @brief  Get reload value.
 *
 * @param  fd           file descriptor of device
 *
 * @return Reload value, -1 on error.
 */
//==============================================================================
static int get_reload(int fd)
{
        uint16_t reload = 0;
        return (ioctl(fd, IOCTL_PWM__GET_RELOAD, &reload) == 0) ? reload : -1;
}

//==============================================================================
/**
 * @brief  Program main function.
 *
 * @param  argc         argument count
 * @param  argv         argument values (device file of PWM channel)
 *
 * @return EXIT_SUCCESS when all checks passed.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        if (argc != 2) {
                printf("Usage: %s <device>\n", argv[0]);
                return EXIT_FAILURE;
        }

        FILE *f = fopen(argv[1], "r+");
        if (not f) {
                perror(argv[1]);
                return EXIT_FAILURE;
        }

        int fd = fileno(f);

        uint32_t clock = 0;
        check((ioctl(fd, IOCTL_PWM__GET_BASE_FREQUENCY, &clock) == 0) and (clock == 72000000),
                "base frequency");

        /* configuration of timer */
        PWM_config_t cfg = {.reload = 1999, .prescaler = 36};
        check(ioctl(fd, IOCTL_PWM__SET_CONFIGURATION, &cfg) == 0, "configuration");
        check(get_reload(fd) == 1999, "reload set by configuration");

        /* refused configurations do not change the timer */
        PWM_auto_adjust_t adj = {.frequency = 0, .reload = 999};
        check(refused(fd, IOCTL_PWM__AUTO_ADJUST, &adj), "frequency 0 refused");

        adj = (PWM_auto_adjust_t) {.frequency = 10, .reload = 99}; // prescaler 72000
        check(refused(fd, IOCTL_PWM__AUTO_ADJUST, &adj), "too low frequency refused");
        check(get_reload(fd) == 1999, "reload not changed by refused configuration");

        /* missing argument */
        check(refused(fd, IOCTL_PWM__SET_CONFIGURATION, NULL), "configuration without argument refused");
        check(refused(fd, IOCTL_PWM__AUTO_ADJUST, NULL), "auto adjust without argument refused");
        check(refused(fd, IOCTL_PWM__GET_BASE_FREQUENCY, NULL), "base frequency without argument refused");
        check(refused(fd, IOCTL_PWM__SET_VALUE, NULL), "set value without argument refused");
        check(refused(fd, IOCTL_PWM__GET_VALUE, NULL), "get value without argument refused");
        check(refused(fd, IOCTL_PWM__GET_RELOAD, NULL), "get reload without argument refused");

        /* final settings, checked also by the board */
        adj = (PWM_auto_adjust_t) {.frequency = 50, .reload = 999};
        check(ioctl(fd, IOCTL_PWM__AUTO_ADJUST, &adj) == 0, "auto adjust");
        check(get_reload(fd) == 999, "reload set by auto adjust");

        uint16_t value = 75;
        check(ioctl(fd, IOCTL_PWM__SET_VALUE, &value) == 0, "set value");

        value = 0;
        check((ioctl(fd, IOCTL_PWM__GET_VALUE, &value) == 0) and (value == 75), "get value");

        fclose(f);

        return global->failed ? EXIT_FAILURE : EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
