/*==============================================================================
File    mqttcli.h

Author  Daniel Zorychta

Brief   Common part of programs mqtt_pub and mqtt_sub: options of connection,
        TCP connection to the broker and libmqtt configuration.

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
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <dnx/misc.h>
#include <dnx/net.h>
#include <dnx/os.h>
#include <dnx/thread.h>
#include <libmqtt.h>

/*==============================================================================
  Exported macros
==============================================================================*/
#define MQTTCLI_DEFAULT_PORT 1883
#define MQTTCLI_KEEPALIVE_S  60
#define MQTTCLI_TIMEOUT_MS   5000
#define MQTTCLI_RECV_TIMEOUT 250 //!< socket receive timeout (loop of subscriber)
#define MQTTCLI_BUF_SIZE     1024

/*==============================================================================
  Exported object types
==============================================================================*/
/** Client. */
typedef struct {
        const char *host;
        u16_t port;
        const char *user;
        const char *password;
        const char *id;
        u16_t keepalive;
        u32_t buf_size;
        libmqtt_qos_t qos;
        SOCKET *sock;
        libmqtt_t *mqtt;
        libmqtt_conf_t conf;
        char idbuf[24];
} mqttcli_t;

/*==============================================================================
  Exported inline functions
==============================================================================*/
//==============================================================================
/**
 * @brief  Default values of client.
 *
 * @param  cli          client
 */
//==============================================================================
static inline void mqttcli_init(mqttcli_t *cli)
{
        memset(cli, 0, sizeof(*cli));
        cli->host = "127.0.0.1";
        cli->port = MQTTCLI_DEFAULT_PORT;
        cli->keepalive = MQTTCLI_KEEPALIVE_S;
        cli->buf_size = MQTTCLI_BUF_SIZE;
        cli->qos = libmqtt_qos__QOS0;
}

//==============================================================================
/**
 * @brief  Parse common option of connection.
 *
 * @param  cli          client
 * @param  argc         number of arguments
 * @param  argv         arguments
 * @param  i            index of option (incremented when value is used)
 *
 * @return 1: option used, 0: not common option, -1: invalid value.
 */
//==============================================================================
static inline int mqttcli_option(mqttcli_t *cli, int argc, char *argv[], int *i)
{
        const char *a = argv[*i];
        bool has = (*i + 1) < argc;

        if (isstreq(a, "-h") and has) {
                cli->host = argv[++(*i)];
        } else if (isstreq(a, "-p") and has) {
                cli->port = atoi(argv[++(*i)]);
        } else if (isstreq(a, "-u") and has) {
                cli->user = argv[++(*i)];
        } else if (isstreq(a, "-P") and has) {
                cli->password = argv[++(*i)];
        } else if (isstreq(a, "-i") and has) {
                cli->id = argv[++(*i)];
        } else if (isstreq(a, "-k") and has) {
                cli->keepalive = atoi(argv[++(*i)]);
                if (cli->keepalive == 0) {
                        return -1;
                }
        } else if (isstreq(a, "-q") and has) {
                int q = atoi(argv[++(*i)]);
                if ((q < 0) or (q > 2)) {
                        return -1;
                }
                cli->qos = (libmqtt_qos_t)q;
        } else {
                return 0;
        }

        return 1;
}

//==============================================================================
/**
 * @brief  Receive function of libmqtt.
 */
//==============================================================================
static inline int mqttcli_recv(struct libmqtt_conf *conf, void *buf, u16_t len)
{
        return socket_recv(conf->socket, buf, len, NET_FLAGS__NONE);
}

//==============================================================================
/**
 * @brief  Send function of libmqtt.
 */
//==============================================================================
static inline int mqttcli_send(struct libmqtt_conf *conf, const void *buf, u16_t len)
{
        return socket_send(conf->socket, buf, len, NET_FLAGS__COPY);
}

//==============================================================================
/**
 * @brief  Time function of libmqtt.
 */
//==============================================================================
static inline i64_t mqttcli_time(void)
{
        return get_uptime_ms();
}

//==============================================================================
/**
 * @brief  Connect to broker.
 *
 * @param  cli          client
 * @param  name         program name (default client ID and messages)
 * @param  subscribe    number of subscribed topics
 *
 * @return true on success (message printed on error).
 */
//==============================================================================
static inline bool mqttcli_connect(mqttcli_t *cli, const char *name, u16_t subscribe)
{
        NET_INET_sockaddr_t addr;
        unsigned a, b, c, d;
        char end;

        if (sscanf(cli->host, "%u.%u.%u.%u%c", &a, &b, &c, &d, &end) == 4) {
                addr.addr = NET_INET_IPv4(a, b, c, d);
        } else if (get_host_by_name("inet", cli->host, &addr, sizeof(addr)) != 0) {
                fprintf(stderr, "%s: %s: host not found\n", name, cli->host);
                return false;
        }
        addr.port = cli->port;

        cli->sock = socket_open("inet", NET_SOCKET_TYPE__STREAM, 0);
        if (not cli->sock) {
                fprintf(stderr, "%s: socket: %s\n", name, strerror(errno));
                return false;
        }

        socket_set_send_timeout(cli->sock, MQTTCLI_TIMEOUT_MS);
        socket_set_recv_timeout(cli->sock, MQTTCLI_RECV_TIMEOUT);

        if (socket_connect(cli->sock, &addr, sizeof(addr)) != 0) {
                fprintf(stderr, "%s: %s:%u: %s\n", name, cli->host, cli->port, strerror(errno));
                return false;
        }

        cli->conf.timeout_ms = MQTTCLI_TIMEOUT_MS;
        cli->conf.rx_buf_size = cli->buf_size;
        cli->conf.tx_buf_size = cli->buf_size;
        cli->conf.out_buf_size = min(cli->buf_size, (u32_t)65535);
        cli->conf.context = cli;
        cli->conf.socket = cli->sock;
        cli->conf.socket_recv = mqttcli_recv;
        cli->conf.socket_send = mqttcli_send;
        cli->conf.get_time_ms = mqttcli_time;
        cli->conf.max_subscribe_topics = max(subscribe, (u16_t)1);
        cli->conf.keep_alive = cli->keepalive;

        cli->mqtt = libmqtt__new(&cli->conf);
        if (not cli->mqtt) {
                fprintf(stderr, "%s: %s\n", name, strerror(ENOMEM));
                return false;
        }

        if (not cli->id) {
                snprintf(cli->idbuf, sizeof(cli->idbuf), "%s-%d", name, (int)getpid());
                cli->id = cli->idbuf;
        }

        libmqtt_connect_params_t params = {
                .user_name = cli->user,
                .password = cli->password,
                .client_id = cli->id,
        };

        int r = libmqtt__connect(cli->mqtt, &params);
        if (r != 0) {
                if (r > 0) {
                        fprintf(stderr, "%s: connection refused (code %d%s)\n", name, r,
                                (r == 4) or (r == 5) ? ": not authorized" : "");
                } else {
                        fprintf(stderr, "%s: connect: %s\n", name, strerror(-r));
                }
                return false;
        }

        return true;
}

//==============================================================================
/**
 * @brief  Disconnect and free client.
 *
 * @param  cli          client
 */
//==============================================================================
static inline void mqttcli_close(mqttcli_t *cli)
{
        if (cli->mqtt) {
                libmqtt__disconnect(cli->mqtt);
                cli->mqtt = libmqtt__delete(cli->mqtt);
        }

        if (cli->sock) {
                socket_close(cli->sock);
                cli->sock = NULL;
        }
}

/*==============================================================================
  End of file
==============================================================================*/
