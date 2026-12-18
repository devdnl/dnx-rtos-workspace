/*==============================================================================
File    mqtt_pub.c

Author  Daniel Zorychta

Brief   Publish MQTT message (options as mosquitto_pub).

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
#include <dnx/misc.h>
#include "mqttcli.h"

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define LINE_SIZE 256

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
        char line[LINE_SIZE];
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(mqtt_pub, STACK_DEPTH_LOW);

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
        printf("Usage: %s [OPTION]... -t TOPIC {-m MESSAGE | -f FILE | -l | -n}\n", name);
        printf("Publish MQTT message (MQTT 3.1.1).\n");
        printf("  -h HOST     broker (default 127.0.0.1)\n");
        printf("  -p PORT     port (default %u)\n", MQTTCLI_DEFAULT_PORT);
        printf("  -t TOPIC    topic\n");
        printf("  -m MESSAGE  message\n");
        printf("  -f FILE     content of file is the message\n");
        printf("  -l          each line of stdin is a message\n");
        printf("  -n          empty message (clears retained message)\n");
        printf("  -q QOS      quality of service 0, 1, 2 (default 0)\n");
        printf("  -r          retain message\n");
        printf("  -u USER     user name\n");
        printf("  -P PASS     password\n");
        printf("  -i ID       client ID (default mqtt_pub-PID)\n");
        printf("  -k SEC      keep alive (default %u s)\n", MQTTCLI_KEEPALIVE_S);
}

//==============================================================================
/**
 * @brief  Publish message.
 *
 * @param  topic        topic
 * @param  msg          message
 * @param  len          length
 * @param  retain       retain flag
 *
 * @return true on success.
 */
//==============================================================================
static bool publish(const char *topic, const void *msg, size_t len, bool retain)
{
        libmqtt_publish_t p = {
                .topic = topic,
                .qos = global->cli.qos,
                .retain = retain,
                .payload = msg,
                .payload_len = len,
        };

        int err = libmqtt__publish(global->cli.mqtt, &p);
        if (err) {
                fprintf(stderr, "mqtt_pub: publish: %s\n", strerror(-err));
                return false;
        }

        return true;
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        const char *topic = NULL;
        const char *message = NULL;
        const char *file = NULL;
        bool lines = false;
        bool null = false;
        bool retain = false;

        mqttcli_init(&global->cli);

        for (int i = 1; i < argc; i++) {
                int r = mqttcli_option(&global->cli, argc, argv, &i);
                if (r < 0) {
                        fprintf(stderr, "mqtt_pub: invalid value of '%s'\n", argv[i - 1]);
                        return EXIT_FAILURE;
                } else if (r > 0) {
                        continue;
                }

                const char *a = argv[i];
                if (isstreq(a, "-t") and (i + 1 < argc)) {
                        topic = argv[++i];
                } else if (isstreq(a, "-m") and (i + 1 < argc)) {
                        message = argv[++i];
                } else if (isstreq(a, "-f") and (i + 1 < argc)) {
                        file = argv[++i];
                } else if (isstreq(a, "-l")) {
                        lines = true;
                } else if (isstreq(a, "-n")) {
                        null = true;
                } else if (isstreq(a, "-r")) {
                        retain = true;
                } else if (isstreq(a, "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else {
                        fprintf(stderr, "mqtt_pub: invalid option '%s' (--help: help)\n", a);
                        return EXIT_FAILURE;
                }
        }

        int sources = (message != NULL) + (file != NULL) + lines + null;
        if (not topic or (sources != 1)) {
                fprintf(stderr, "mqtt_pub: topic and one of -m, -f, -l, -n required (--help: help)\n");
                return EXIT_FAILURE;
        }

        if (file) {
                FILE *f = fopen(file, "r");
                if (not f) {
                        fprintf(stderr, "mqtt_pub: %s: %s\n", file, strerror(errno));
                        return EXIT_FAILURE;
                }
                fclose(f);
        }

        if (not mqttcli_connect(&global->cli, "mqtt_pub", 0)) {
                mqttcli_close(&global->cli);
                return EXIT_FAILURE;
        }

        bool ok = true;

        if (message) {
                ok = publish(topic, message, strlen(message), retain);

        } else if (null) {
                ok = publish(topic, NULL, 0, retain);

        } else if (file) {
                libmqtt_publish_file_t p = {.topic = topic,
                        .qos = global->cli.qos,
                        .retain = retain,
                        .path = file};
                int err = libmqtt__publish_file(global->cli.mqtt, &p);
                if (err) {
                        fprintf(stderr, "mqtt_pub: publish: %s\n", strerror(-err));
                        ok = false;
                }

        } else {
                while (ok and fgets(global->line, sizeof(global->line), stdin)) {
                        size_t len = strcspn(global->line, "\r\n");
                        ok = publish(topic, global->line, len, retain);
                        libmqtt__loop_once(global->cli.mqtt);
                }
        }

        mqttcli_close(&global->cli);

        return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

/*==============================================================================
  End of file
==============================================================================*/
