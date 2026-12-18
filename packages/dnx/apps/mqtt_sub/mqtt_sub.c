/*==============================================================================
File    mqtt_sub.c

Author  Daniel Zorychta

Brief   Subscribe MQTT topics and print received messages (options as
        mosquitto_sub).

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
#include <string.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <dnx/misc.h>
#include "mqttcli.h" // packages/dnx/apps/mqtt_pub

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define MAX_TOPICS 8
#define ETX        0x03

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
        mqttcli_t cli;
        libmqtt_subscribe_t sub[MAX_TOPICS];
        bool verbose;
        u32_t count; // finish after count messages (0: never)
        u32_t received;
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(mqtt_sub, STACK_DEPTH_LOW);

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
        printf("Usage: %s [OPTION]... -t TOPIC [-t TOPIC]...\n", name);
        printf("Subscribe MQTT topics (wildcards + and #) and print messages until CTRL+C.\n");
        printf("  -h HOST   broker (default 127.0.0.1)\n");
        printf("  -p PORT   port (default %u)\n", MQTTCLI_DEFAULT_PORT);
        printf("  -t TOPIC  topic filter (max %u)\n", MAX_TOPICS);
        printf("  -v        print topic before message\n");
        printf("  -C COUNT  finish after COUNT messages\n");
        printf("  -W SEC    finish after SEC seconds\n");
        printf("  -q QOS    quality of service 0, 1, 2 (default 0)\n");
        printf("  -u USER   user name\n");
        printf("  -P PASS   password\n");
        printf("  -i ID     client ID (default mqtt_sub-PID)\n");
        printf("  -k SEC    keep alive (default %u s)\n", MQTTCLI_KEEPALIVE_S);
}

//==============================================================================
/**
 * @brief  Message callback.
 *
 * @param  msg          message
 */
//==============================================================================
static void on_message(libmqtt_subscribe_msg_t *msg)
{
        if (global->verbose) {
                printf("%.*s ", (int)msg->topic_len, msg->topic);
        }

        fwrite(msg->payload, 1, msg->payload_len, stdout);
        printf("\n");
        fflush(stdout);

        global->received++;
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        size_t topics = 0;
        unsigned long timeout = 0;

        mqttcli_init(&global->cli);

        for (int i = 1; i < argc; i++) {
                int r = mqttcli_option(&global->cli, argc, argv, &i);
                if (r < 0) {
                        fprintf(stderr, "mqtt_sub: invalid value of '%s'\n", argv[i - 1]);
                        return EXIT_FAILURE;
                } else if (r > 0) {
                        continue;
                }

                const char *a = argv[i];
                if (isstreq(a, "-t") and (i + 1 < argc)) {
                        if (topics >= MAX_TOPICS) {
                                fprintf(stderr, "mqtt_sub: too many topics\n");
                                return EXIT_FAILURE;
                        }
                        global->sub[topics].topic = argv[++i];
                        global->sub[topics].callback = on_message;
                        topics++;
                } else if (isstreq(a, "-v")) {
                        global->verbose = true;
                } else if (isstreq(a, "-C") and (i + 1 < argc)) {
                        global->count = strtoul(argv[++i], NULL, 0);
                } else if (isstreq(a, "-W") and (i + 1 < argc)) {
                        timeout = strtoul(argv[++i], NULL, 0);
                } else if (isstreq(a, "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else {
                        fprintf(stderr, "mqtt_sub: invalid option '%s' (--help: help)\n", a);
                        return EXIT_FAILURE;
                }
        }

        if (topics == 0) {
                fprintf(stderr, "mqtt_sub: topic required (--help: help)\n");
                return EXIT_FAILURE;
        }

        for (size_t i = 0; i < topics; i++) {
                global->sub[i].qos = global->cli.qos;
        }

        if (not mqttcli_connect(&global->cli, "mqtt_sub", topics)) {
                mqttcli_close(&global->cli);
                return EXIT_FAILURE;
        }

        int err = libmqtt__subscribe(global->cli.mqtt, global->sub, topics);
        if (err) {
                fprintf(stderr, "mqtt_sub: subscribe: %s\n", strerror(err < 0 ? -err : EACCES));
                mqttcli_close(&global->cli);
                return EXIT_FAILURE;
        }

        ioctl(fileno(stdin), IOCTL_VFS__NON_BLOCKING_RD_MODE);

        int ret = EXIT_SUCCESS;
        u32_t t0 = get_uptime_ms();

        while (not process_is_terminate_requested()) {
                clearerr(stdin);
                if (getchar() == ETX) {
                        break;
                }

                err = libmqtt__loop_once(global->cli.mqtt);
                if (err and (err != -EFBIG)) {
                        fprintf(stderr, "mqtt_sub: connection: %s\n", strerror(-err));
                        ret = EXIT_FAILURE;
                        break;
                }

                if (global->count and (global->received >= global->count)) {
                        break;
                }

                if (timeout and (((u32_t)get_uptime_ms() - t0) >= timeout * 1000)) {
                        ret = global->count ? EXIT_FAILURE : EXIT_SUCCESS;
                        break;
                }
        }

        ioctl(fileno(stdin), IOCTL_VFS__DEFAULT_RD_MODE);

        mqttcli_close(&global->cli);

        return ret;
}

/*==============================================================================
  End of file
==============================================================================*/
