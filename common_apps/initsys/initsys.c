/*==============================================================================
@file   initsys.c

@author Daniel Zorychta

@brief  Service manager: early system initialization (drivers of console and
        /etc selected by arguments) and start of the service manager.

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

/*
 * Program "initsys" can be used instead of initd (kernel configuration
 * __OS_INIT_PROG__). Only parts needed to read unit files are here: root file
 * system, console and /etc. Other drivers, mounts and services are described by
 * unit files in /etc/init (ROMFS content: app-romfs/init).
 *
 * Drivers of the early stage are selected by arguments, by default only the
 * ROMFS partition is initialized (no console):
 *      --driver <module>[:<major>[:<minor>[:<node>[:<config>]]]]
 *                       driver (repeated, in order of arguments)
 *      --gpio <n>       GPIO ports 0..n-1 (/dev/gpio is port 0)
 *      --console <file> file of stdin, stdout and stderr (e.g. /dev/tty0)
 *      --romfs <config> configuration of MEMBLOCK driver of /etc
 * e.g. __OS_INIT_PROG__ (one line):
 *      "initsys --gpio 12 --driver AFM --driver UART:0:0:/dev/ttyS0
 *       --driver TTY:0:0:/dev/tty0:input_file=/dev/ttyS0,output_file=/dev/ttyS0
 *       --console /dev/tty0"
 * Other arguments are arguments of the service manager (initsys_run()).
 */

/*==============================================================================
  Include files
==============================================================================*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <dnx/misc.h>
#include <dnx/os.h>
#include <dnx/thread.h>
#include <unistd.h>
#include "initsys_core.h"

/*==============================================================================
  Local object definitions
==============================================================================*/
/** ROMFS partition used when --romfs is not given */
#define ROMFS_DEFAULT "memory_address=0x08080000,block_size=0x80000,access=rdonly"
#define GPIO_PORTS_MAX 32
#define DRIVER_SPEC_LEN 128

/** options of the early stage */
typedef struct {
        const char *romfs;
        const char *console;
        int argc;      //!< arguments with --driver and --gpio (executed in order)
        char **argv;
        const char *invalid; //!< invalid argument, reported when console works
} options_t;

/** driver of --driver option */
typedef struct {
        char spec[DRIVER_SPEC_LEN];
        const char *module;
        int major;
        int minor;
        const char *node;
        const char *config;
} driver_t;

GLOBAL_VARIABLES_SECTION {
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(initsys, STACK_DEPTH_LARGE);

/*==============================================================================
  Function definitions
==============================================================================*/
//==============================================================================
/**
 * @brief Function converts value of argument to number (0..max).
 */
//==============================================================================
static bool get_number(const char *str, int max, int *value)
{
        char *end = NULL;
        long n = strtol(str, &end, 0);
        if ((end == str) or (*end != '\0') or (n < 0) or (n > max)) {
                return false;
        }

        *value = n;
        return true;
}

//==============================================================================
/**
 * @brief Function parses <module>[:<major>[:<minor>[:<node>[:<config>]]]].
 *        Config is the rest of the text (it can contain ':').
 */
//==============================================================================
static bool parse_driver(const char *arg, driver_t *drv)
{
        if (strlen(arg) >= sizeof(drv->spec)) {
                return false;
        }

        strcpy(drv->spec, arg);
        drv->module = drv->spec;
        drv->major = 0;
        drv->minor = 0;
        drv->node = NULL;
        drv->config = NULL;

        char *field[4] = {NULL, NULL, NULL, NULL}; // major, minor, node, config
        char *str = drv->spec;
        for (int i = 0; i < 4; i++) {
                str = strchr(str, ':');
                if (not str) {
                        break;
                }
                *str++ = '\0';
                field[i] = str;

                if (i == 2) {
                        // config: rest of the text
                        char *cfg = strchr(str, ':');
                        if (cfg) {
                                *cfg++ = '\0';
                                field[3] = cfg;
                        }
                        break;
                }
        }

        if (isstrempty(drv->module) or
            (field[0] and not isstrempty(field[0]) and not get_number(field[0], 255, &drv->major)) or
            (field[1] and not isstrempty(field[1]) and not get_number(field[1], 255, &drv->minor))) {
                return false;
        }

        if (field[2] and not isstrempty(field[2])) {
                drv->node = field[2];
        }

        if (field[3] and not isstrempty(field[3])) {
                drv->config = field[3];
        }

        return true;
}

//==============================================================================
/**
 * @brief Function initializes base system of board (the same as in initd).
 */
//==============================================================================
static void early_init(const options_t *opt)
{
        mount("ramfs", "", "/", "");

        mkdir("/dev", 0777);
        mkdir("/tmp", 0777);
        mkdir("/run", 0777);
        mkdir("/mnt", 0777);
        mkdir("/proc", 0777);
        mkdir("/etc", 0777);
        chmod("/tmp", 0777);
        chmod("/run", 0777);

        mount("procfs", "", "/proc", "");

#if __LIBC_PERMISSIONS_ENABLE__ == _YES_
        mkdir("/home", 0755);      // home folders of users
        mkdir("/home/user", 0700); // home folder of example user (user.service)
        chown("/home/user", 1000, 1000);
#endif

        mkdir("/bin", 0777);
        if (mount("appsetfs", "", "/bin", "") != 0) {
                remove("/bin");
        }

        // drivers of console and /etc (e.g. pins and UART), others can be units
        for (int i = 0; i < opt->argc; i++) {
                if (isstreq(opt->argv[i], "--gpio") and (i + 1 < opt->argc)) {
                        int ports = 0;
                        get_number(opt->argv[++i], GPIO_PORTS_MAX, &ports);
                        for (int port = 0; port < ports; port++) {
                                driver_init("GPIO", port, 0, (port == 0) ? "/dev/gpio" : NULL, NULL);
                        }

                } else if (isstreq(opt->argv[i], "--driver") and (i + 1 < opt->argc)) {
                        driver_t drv;
                        if (parse_driver(opt->argv[++i], &drv)) {
                                driver_init(drv.module, drv.major, drv.minor, drv.node, drv.config);
                        }
                }
        }

        // without console messages are not printed (stdin, stdout, stderr: NULL)
        if (opt->console) {
                stdin = fopen(opt->console, "r+");
                stdout = stdin;
                stderr = stdin;
        }

        // source of /etc: ROMFS partition
        driver_init("MEMBLOCK", 0, 0, "/dev/romfs", opt->romfs);
        if (mount("romfs", "/dev/romfs", "/etc", "validate") != 0) {
                perror("/etc");
        }
}

//==============================================================================
/**
 * @brief Program main function
 */
//==============================================================================
int main(int argc, char *argv[])
{
        options_t opt = {.romfs = ROMFS_DEFAULT, .argc = argc, .argv = argv};

        // options of early stage are removed from arguments of service manager
        char *args[argc + 1];
        int count = 0;

        for (int i = 0; i < argc; i++) {
                const char *arg = argv[i];
                bool value = (i + 1 < argc);
                int n;
                driver_t drv;

                if (isstreq(arg, "--gpio")) {
                        if (not value or not get_number(argv[++i], GPIO_PORTS_MAX, &n)) {
                                opt.invalid = arg;
                        }
                } else if (isstreq(arg, "--driver")) {
                        if (not value or not parse_driver(argv[++i], &drv)) {
                                opt.invalid = arg;
                        }
                } else if (isstreq(arg, "--console")) {
                        if (value) {
                                opt.console = argv[++i];
                        } else {
                                opt.invalid = arg;
                        }
                } else if (isstreq(arg, "--romfs")) {
                        if (value) {
                                opt.romfs = argv[++i];
                        } else {
                                opt.invalid = arg;
                        }
                } else {
                        args[count++] = argv[i];
                }
        }

        args[count] = NULL;

        // base system is already prepared when initsys is not the first program
        struct stat st;
        if (stat("/proc", &st) != 0) {
                early_init(&opt);
        }

        // system is started also with invalid argument: error is visible on console (if any)
        if (opt.invalid) {
                printf("%s: invalid value of %s\n", argv[0], opt.invalid);
        }

        return initsys_run(count, args);
}

/*==============================================================================
  End of file
==============================================================================*/
