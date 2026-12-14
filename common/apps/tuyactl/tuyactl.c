/*==============================================================================
File    tuyactl.c

Author  Daniel Zorychta

Brief   Control of Tuya devices over the local network (protocols 3.3 and 3.4).

        Usage: tuyactl [options] -c <config> <device> <on|off|status>
               tuyactl [options] <ip> <device id> <local key> <on|off|status>

          -c <config>   configuration file with devices (conf_parser format)
          -n <netname>  network name (default: inet)
          -V <version>  protocol version of the device (default: 3.4)
          -d <dp>       data point ID of on/off commands (default: 1)
          -w <s>        timeout in seconds (default: 3)
          -h            help with an example configuration

        Options -V and -d override values of the configuration file.

        Configuration file: one section per device, the section name is the
        <device> argument. Keys "ip", "id" and "key" are required, "version"
        (3.3 or 3.4) and "dp" are optional. Put the local key in single
        quotes: the value is then taken literally (also "#", spaces, "`").

          # /etc/tuya.conf
          [living_room]
          ip      = 192.168.0.112
          id      = bf0123456789abcdefghij
          key     = '0123456789abcdef'
          version = 3.4

        Make the configuration file readable only by its owner. A local key
        given in the command line is visible in the shell history and process
        list; in dsh use single quotes (in double quotes "`" and "$" are
        expanded).

        "status" prints the JSON with all data points; "on" and "off" set the
        boolean data point <dp> and then print the JSON with all data points.

        Device ID, local key and protocol version can be read by
        "tinytuya scan" and "tinytuya wizard" (devices.json).

        Exit status: 0 on success, 1 on error.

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
#include <string.h>
#include <dnx/os.h>
#include <dnx/misc.h>
#include <conf_parser.h>
#include "tuya_dnx.h"

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define DEFAULT_TIMEOUT 3
#define CONF_KEY_MAX    64

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        tuya_dnx_t dnx;
        tuya_t tuya;
        char json[TUYA_JSON_MAX];
        conf_parser_t *conf;
        char conf_key[CONF_KEY_MAX];
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(tuyactl, STACK_DEPTH_MEDIUM);

/*==============================================================================
  Function definitions
==============================================================================*/
//==============================================================================
/**
 * @brief  Print usage.
 *
 * @param  name         program name
 */
//==============================================================================
static void usage(const char *name)
{
        printf("Usage: %s [options] -c <config> <device> <on|off|status>\n"
               "       %s [options] <ip> <device id> <local key> <on|off|status>\n"
               "\n"
               "Options:\n"
               "  -c <config>   configuration file with devices\n"
               "  -n <netname>  network name (default: inet)\n"
               "  -V <version>  protocol version: 3.3 or 3.4 (default: 3.4)\n"
               "  -d <dp>       data point of on/off (default: 1)\n"
               "  -w <s>        timeout in seconds (default: 3)\n"
               "  -h            this help\n"
               "\n"
               "Options -V and -d override values of the configuration file.\n"
               "\n"
               "Example configuration (one section per device, keys version and dp\n"
               "are optional, local key in single quotes is taken literally):\n"
               "\n"
               "  [living_room]\n"
               "  ip      = 192.168.0.112\n"
               "  id      = bf0123456789abcdefghij\n"
               "  key     = '0123456789abcdef'\n"
               "  version = 3.4\n"
               "  dp      = 1\n"
               "\n"
               "  [garage]\n"
               "  ip      = 192.168.0.33\n"
               "  id      = bf9876543210zyxwvutsrq\n"
               "  key     = 'fedcba9876543210'\n"
               "\n"
               "Example: %s -c /etc/tuya.conf living_room on\n",
                name, name, name);
}

//==============================================================================
/**
 * @brief  Parse the protocol version.
 *
 * @param  str          version string ("3.3" or "3.4")
 *
 * @return TUYA_VERSION_33, TUYA_VERSION_34 or 0 if invalid.
 */
//==============================================================================
static int parse_version(const char *str)
{
        if (strcmp(str, "3.3") == 0) {
                return TUYA_VERSION_33;
        } else if (strcmp(str, "3.4") == 0) {
                return TUYA_VERSION_34;
        } else {
                return 0;
        }
}

//==============================================================================
/**
 * @brief  Parse a positive decimal number.
 *
 * @param  str          number string
 * @param  value        [out] number
 *
 * @return true on success.
 */
//==============================================================================
static bool parse_number(const char *str, unsigned long *value)
{
        char *end = NULL;
        unsigned long val = strtoul(str, &end, 10);

        if ((end == str) or (*end != '\0') or (val == 0)) {
                return false;
        }

        *value = val;
        return true;
}

//==============================================================================
/**
 * @brief  Read a value of the device section.
 *
 * @param  device       device (section) name
 * @param  key          key
 *
 * @return Value or NULL if not set.
 */
//==============================================================================
static const char *conf_get(const char *device, const char *key)
{
        int n = snprintf(global->conf_key, sizeof(global->conf_key), "%s.%s", device, key);
        if ((n <= 0) or (cast(size_t, n) >= sizeof(global->conf_key))) {
                return NULL;
        }

        return conf_parser__get_value(global->conf, global->conf_key);
}

//==============================================================================
/**
 * @brief  Text of the error code.
 *
 * @param  err          error code of the tuya library
 */
//==============================================================================
static const char *error_text(int err)
{
        switch (err) {
        case TUYA_ERR_ARG:
                return "invalid argument";
        case TUYA_ERR_IO:
                return "no connection, timeout or /dev/crypto missing";
        case TUYA_ERR_PROTO:
                return "protocol error";
        case TUYA_ERR_AUTH:
                return "verification failed (wrong local key or protocol version?)";
        case TUYA_ERR_CRYPTO:
                return "crypto error";
        case TUYA_ERR_DEVICE:
                return "device refused the command";
        case TUYA_ERR_REFUSED:
                return "no answer to the handshake (wrong local key or protocol version?)";
        case TUYA_ERR_SIZE:
                return "data too long";
        default:
                return "unknown error";
        }
}

//==============================================================================
/**
 * @brief Program main function
 */
//==============================================================================
int main(int argc, char *argv[])
{
        const char *netname = "inet";
        const char *conf_path = NULL;
        int version = 0;
        unsigned long dp = 0;
        unsigned long timeout = DEFAULT_TIMEOUT;
        const char *args[4] = {NULL, NULL, NULL, NULL};
        int nargs = 0;
        int status = EXIT_FAILURE;

        for (int i = 1; i < argc; i++) {
                const char *a = argv[i];
                bool value = (i + 1 < argc);

                if ((strcmp(a, "-h") == 0) or (strcmp(a, "--help") == 0)) {
                        usage(argv[0]);
                        return EXIT_SUCCESS;
                } else if ((strcmp(a, "-c") == 0) and value) {
                        conf_path = argv[++i];
                } else if ((strcmp(a, "-n") == 0) and value) {
                        netname = argv[++i];
                } else if ((strcmp(a, "-V") == 0) and value) {
                        version = parse_version(argv[++i]);
                        if (version == 0) {
                                usage(argv[0]);
                                return EXIT_FAILURE;
                        }
                } else if ((strcmp(a, "-d") == 0) and value) {
                        if (not parse_number(argv[++i], &dp)) {
                                usage(argv[0]);
                                return EXIT_FAILURE;
                        }
                } else if ((strcmp(a, "-w") == 0) and value) {
                        if (not parse_number(argv[++i], &timeout)) {
                                usage(argv[0]);
                                return EXIT_FAILURE;
                        }
                } else if ((a[0] == '-') or (nargs == 4)) {
                        usage(argv[0]);
                        return EXIT_FAILURE;
                } else {
                        args[nargs++] = a;
                }
        }

        const int nargs_req = conf_path ? 2 : 4;
        const char *cmd = (nargs == nargs_req) ? args[nargs - 1] : NULL;

        if ((cmd == NULL) or (timeout > 3600UL) or
                ((strcmp(cmd, "on") != 0) and (strcmp(cmd, "off") != 0) and (strcmp(cmd, "status") != 0))) {
                usage(argv[0]);
                return EXIT_FAILURE;
        }

        const char *ip = args[0];
        const char *id = args[1];
        const char *key = args[2];

        if (conf_path) {
                const char *device = args[0];

                global->conf = conf_parser__new(conf_path);
                if (not global->conf) {
                        fprintf(stderr,
                                "%s: cannot read configuration file %s (missing file or syntax "
                                "error)\n",
                                argv[0], conf_path);
                        return EXIT_FAILURE;
                }

                ip = conf_get(device, "ip");
                id = conf_get(device, "id");
                key = conf_get(device, "key");

                if (not ip and not id and not key) {
                        fprintf(stderr, "%s: device '%s' not found in %s\n", argv[0], device, conf_path);
                        goto finish;
                }

                if (not ip or not id or not key) {
                        fprintf(stderr, "%s: device '%s': keys 'ip', 'id' and 'key' are required\n", argv[0],
                                device);
                        goto finish;
                }

                const char *ver = conf_get(device, "version");
                if ((version == 0) and ver) {
                        version = parse_version(ver);
                        if (version == 0) {
                                fprintf(stderr, "%s: device '%s': invalid version '%s'\n", argv[0], device,
                                        ver);
                                goto finish;
                        }
                }

                const char *dpstr = conf_get(device, "dp");
                if ((dp == 0) and dpstr and not parse_number(dpstr, &dp)) {
                        fprintf(stderr, "%s: device '%s': invalid dp '%s'\n", argv[0], device, dpstr);
                        goto finish;
                }
        }

        if (strlen(key) != TUYA_KEY_SIZE) {
                fprintf(stderr, "%s: local key must have %u characters (has %u)\n", argv[0],
                        cast(unsigned, TUYA_KEY_SIZE), cast(unsigned, strlen(key)));
                goto finish;
        }

        if (version == 0) {
                version = TUYA_VERSION_34;
        }

        if (dp == 0) {
                dp = 1;
        }

        int err = tuya_dnx_open(&global->dnx, &global->tuya, netname, ip, id, key, version,
                cast(unsigned, timeout) * 1000U);

        if (err == TUYA_OK) {
                if (strcmp(cmd, "status") != 0) {
                        err = tuya_set_bool(&global->tuya, cast(unsigned, dp), strcmp(cmd, "on") == 0);
                }
        }

        if (err == TUYA_OK) {
                err = tuya_get_status(&global->tuya, global->json, sizeof(global->json));
        }

        tuya_dnx_close(&global->dnx);

        if (err != TUYA_OK) {
                fprintf(stderr, "%s: %s (%d)\n", argv[0], error_text(err), err);
        } else {
                puts(global->json);
                status = EXIT_SUCCESS;
        }

finish:
        if (global->conf) {
                global->conf = conf_parser__delete(global->conf);
        }

        return status;
}

/*==============================================================================
  End of file
==============================================================================*/
