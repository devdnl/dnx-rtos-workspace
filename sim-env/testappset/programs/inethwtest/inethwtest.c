/*==============================================================================
File    inethwtest.c

Author  Daniel Zorychta

Brief   Test of TCP/IP stack based on hardware sockets (kernel net/inethw) with
        a device without loopback (W5500), started by sim-env/inethw/tests:

        inethwtest client <network> <address>
                tests of client sockets, <address> is a host with TCP echo and
                UDP echo (upper case) on port 7 (models/netdev.lua)
        inethwtest server <network> <port> <connections>
                accepts all connections at first and then works as TCP echo of
                each of them until it is closed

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
#include <errno.h>
#include <unistd.h>
#include <sys/socket.h>
#include <dnx/os.h>
#include <dnx/net.h>
#include <dnx/misc.h>

/*==============================================================================
  Local macros
==============================================================================*/
#define SOCKETS   8 /* sockets of W5500 */
#define ECHO_PORT 7
#define BULK_SIZE 6000 /* more than buffers of socket */

/* checks condition, the test is finished on error */
#define CHECK(_cond, ...)                                                        \
        do {                                                                     \
                if (not(_cond)) {                                                \
                        snprintf(global->msg, sizeof(global->msg), __VA_ARGS__); \
                        ok = false;                                              \
                        goto cleanup;                                            \
                }                                                                \
        } while (0)

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        const char *netname;
        NET_INET_sockaddr_t host;
        unsigned executed;
        unsigned failed;
        char msg[128];
        u8_t tx[BULK_SIZE];
        u8_t rx[BULK_SIZE];
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(inethwtest, STACK_SIZE_2K);

/*==============================================================================
  Function definitions
==============================================================================*/
//==============================================================================
/**
 * @brief  Open socket with timeouts.
 *
 * @param  type         socket type
 *
 * @return Socket or NULL.
 */
//==============================================================================
static SOCKET *open_socket(NET_socket_type_t type)
{
        SOCKET *s = socket_open(global->netname, type, 0);
        if (s) {
                socket_set_recv_timeout(s, 5000);
                socket_set_send_timeout(s, 5000);
        }
        return s;
}

//==============================================================================
/**
 * @brief  Close socket if it is opened.
 *
 * @param  s            socket
 */
//==============================================================================
static void close_socket(SOCKET **s)
{
        if (*s) {
                socket_close(*s);
                *s = NULL;
        }
}

//==============================================================================
/**
 * @brief  Receive given number of bytes.
 *
 * @param  s            socket
 * @param  buf          buffer
 * @param  len          number of bytes
 *
 * @return true on success.
 */
//==============================================================================
static bool recv_all(SOCKET *s, u8_t *buf, size_t len)
{
        while (len > 0) {
                int n = socket_read(s, buf, len);
                if (n <= 0) {
                        return false;
                }
                buf += n;
                len -= n;
        }
        return true;
}

//==============================================================================
/**
 * @brief  All sockets of device are used, the next one is not available.
 */
//==============================================================================
static bool test_all_sockets(void)
{
        SOCKET *s[SOCKETS + 1] = {NULL};
        bool ok = true;

        for (size_t round = 0; round < 2; round++) {
                for (size_t i = 0; i < SOCKETS; i++) {
                        CHECK((s[i] = open_socket(NET_SOCKET_TYPE__STREAM)) != NULL, "socket_open(%u)",
                                (unsigned)i);
                        CHECK(socket_connect(s[i], &global->host, sizeof(global->host)) == 0,
                                "round %u, connection %u: %s", (unsigned)round, (unsigned)i, strerror(errno));
                }

                s[SOCKETS] = open_socket(NET_SOCKET_TYPE__STREAM);
                CHECK(s[SOCKETS] != NULL, "socket_open() allocates socket of device");
                errno = 0;
                int r = socket_connect(s[SOCKETS], &global->host, sizeof(global->host));
                CHECK((r != 0) and (errno == EUSERS), "connection over limit: %d (%s)", r, strerror(errno));

                for (size_t i = 0; i < SOCKETS; i++) {
                        u8_t c = 'a' + i;
                        CHECK(socket_write(s[i], &c, 1) == 1, "send(%u): %s", (unsigned)i, strerror(errno));
                }

                for (size_t i = 0; i < SOCKETS; i++) {
                        u8_t c = 0;
                        CHECK(recv_all(s[i], &c, 1) and (c == 'a' + i), "recv(%u): %u", (unsigned)i, c);
                }

                /* a socket is free after close, also when closing is not finished */
                close_socket(&s[0]);
                msleep(100);
                CHECK(socket_connect(s[SOCKETS], &global->host, sizeof(global->host)) == 0,
                        "connection after close: %s", strerror(errno));

                for (size_t i = 0; i <= SOCKETS; i++) {
                        close_socket(&s[i]);
                }
        }

cleanup:
        for (size_t i = 0; i <= SOCKETS; i++) {
                close_socket(&s[i]);
        }
        return ok;
}

//==============================================================================
/**
 * @brief  Datagram is read in parts by recv(), recvfrom() drops the rest.
 */
//==============================================================================
static bool test_datagram(void)
{
        char buf[16];
        NET_INET_sockaddr_t from;
        bool ok = true;

        SOCKET *s = open_socket(NET_SOCKET_TYPE__DATAGRAM);
        CHECK(s != NULL, "socket_open()");

        CHECK(socket_sendto(s, "abcdefgh", 8, NET_FLAGS__NONE, &global->host, sizeof(global->host)) == 8,
                "sendto: %s", strerror(errno));
        CHECK(socket_sendto(s, "second", 6, NET_FLAGS__NONE, &global->host, sizeof(global->host)) == 6,
                "sendto: %s", strerror(errno));
        CHECK((socket_read(s, buf, 5) == 5) and (memcmp(buf, "ABCDE", 5) == 0), "the first part");
        CHECK((socket_read(s, buf, sizeof(buf)) == 3) and (memcmp(buf, "FGH", 3) == 0), "the second part");

        int n = socket_recvfrom(s, buf, 2, NET_FLAGS__NONE, &from, sizeof(from));
        CHECK((n == 2) and (memcmp(buf, "SE", 2) == 0), "recvfrom: %d", n);
        CHECK((from.addr == global->host.addr) and (from.port == ECHO_PORT), "source address %08X:%u",
                (unsigned)from.addr, from.port);

        socket_set_recv_timeout(s, 300);
        n = socket_read(s, buf, sizeof(buf));
        CHECK((n < 0) and (errno == ETIME), "rest of datagram is not dropped: %d (%s)", n, strerror(errno));

        CHECK(socket_connect(s, &global->host, sizeof(global->host)) == 0, "connect: %s", strerror(errno));
        CHECK(socket_write(s, global->tx, 1472) == 1472, "the biggest datagram: %s", strerror(errno));
        CHECK(socket_read(s, global->rx, sizeof(global->rx)) == 1472, "echo of the biggest datagram: %s",
                strerror(errno));
        CHECK((socket_write(s, global->tx, 1473) < 0) and (errno == EFBIG), "too big datagram: %s",
                strerror(errno));

cleanup:
        close_socket(&s);
        return ok;
}

//==============================================================================
/**
 * @brief  Data are received after shutdown of sending, then end of connection
 *         is reported.
 */
//==============================================================================
static bool test_half_close(void)
{
        bool ok = true;

        for (size_t i = 0; i < BULK_SIZE; i++) {
                global->tx[i] = i % 251;
        }
        memset(global->rx, 0, BULK_SIZE);

        SOCKET *s = open_socket(NET_SOCKET_TYPE__STREAM);
        CHECK(s != NULL, "socket_open()");
        CHECK(socket_connect(s, &global->host, sizeof(global->host)) == 0, "connect: %s", strerror(errno));
        CHECK(socket_write(s, global->tx, 1500) == 1500, "send: %s", strerror(errno));
        CHECK(socket_shutdown(s, NET_SHUT__WR) == 0, "shutdown: %s", strerror(errno));
        CHECK(socket_write(s, global->tx, 1) < 0, "send after shutdown");
        CHECK(recv_all(s, global->rx, 1500) and (memcmp(global->tx, global->rx, 1500) == 0),
                "data after shutdown");

        int n = socket_read(s, global->rx, 1);
        CHECK((n < 0) and ((errno == ECONNABORTED) or (errno == ECONNRESET)), "end of connection: %d (%s)", n,
                strerror(errno));

cleanup:
        close_socket(&s);
        return ok;
}

//==============================================================================
/**
 * @brief  Data that do not fit in buffers: receiver reads later.
 */
//==============================================================================
static bool test_window(void)
{
        bool ok = true;

        SOCKET *s = open_socket(NET_SOCKET_TYPE__STREAM);
        CHECK(s != NULL, "socket_open()");
        CHECK(socket_connect(s, &global->host, sizeof(global->host)) == 0, "connect: %s", strerror(errno));

        memset(global->rx, 0, BULK_SIZE);
        CHECK(socket_write(s, global->tx, BULK_SIZE) == BULK_SIZE, "send: %s", strerror(errno));
        msleep(1000);
        CHECK(recv_all(s, global->rx, BULK_SIZE), "recv: %s", strerror(errno));
        CHECK(memcmp(global->tx, global->rx, BULK_SIZE) == 0, "wrong data");

cleanup:
        close_socket(&s);
        return ok;
}

//==============================================================================
/**
 * @brief  Errors of addresses.
 */
//==============================================================================
static bool test_errors(void)
{
        bool ok = true;
        NET_INET_status_t st;
        NET_family_t family;
        NET_INET_sockaddr_t addr = {.addr = NET_INET_IPv4_LOOPBACK, .port = ECHO_PORT};

        SOCKET *s = open_socket(NET_SOCKET_TYPE__STREAM);
        CHECK(s != NULL, "socket_open()");
        CHECK((socket_connect(s, &addr, sizeof(addr)) != 0) and (errno == ENXIO), "loopback: %s",
                strerror(errno));

        CHECK(ifstatus(global->netname, &family, &st, sizeof(st)) == 0, "ifstatus: %s", strerror(errno));
        addr.addr = st.address;
        CHECK((socket_connect(s, &addr, sizeof(addr)) != 0) and (errno == ENXIO), "own address: %s",
                strerror(errno));

        addr = global->host;
        addr.port = 81;
        CHECK((socket_connect(s, &addr, sizeof(addr)) != 0) and (errno == ECONNRESET),
                "refused connection: %s", strerror(errno));

        addr.addr = global->host.addr + 100;
        CHECK((socket_connect(s, &addr, sizeof(addr)) != 0) and (errno == ECONNABORTED), "no host: %s",
                strerror(errno));

        CHECK(socket_connect(s, &global->host, sizeof(global->host)) == 0, "connection after errors: %s",
                strerror(errno));

cleanup:
        close_socket(&s);
        return ok;
}

//==============================================================================
/**
 * @brief  Socket options.
 */
//==============================================================================
static bool test_options(void)
{
        bool ok = true;
        int on = 1;
        int idle = 30;
        int val = 0;
        socklen_t len = sizeof(val);

        SOCKET *s = open_socket(NET_SOCKET_TYPE__STREAM);
        CHECK(s != NULL, "socket_open()");
        CHECK(socket_setopt(s, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof(on)) == 0,
                "SO_KEEPALIVE before connection");
        CHECK(socket_connect(s, &global->host, sizeof(global->host)) == 0, "connect: %s", strerror(errno));
        CHECK(socket_setopt(s, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle)) == 0, "TCP_KEEPIDLE: %s",
                strerror(errno));
        CHECK((socket_getopt(s, IPPROTO_TCP, TCP_KEEPIDLE, &val, &len) == 0) and (val == 30),
                "TCP_KEEPIDLE: %d", val);
        CHECK(socket_setopt(s, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on)) == 0, "TCP_NODELAY: %s",
                strerror(errno));
        CHECK((socket_getopt(s, SOL_SOCKET, SO_RCVBUF, &val, &len) == 0) and (val == 2048), "SO_RCVBUF: %d",
                val);
        CHECK((socket_setopt(s, IPPROTO_TCP, TCP_KEEPCNT, &on, sizeof(on)) != 0) and (errno == ENOPROTOOPT),
                "TCP_KEEPCNT: %s", strerror(errno));

cleanup:
        close_socket(&s);
        return ok;
}

//==============================================================================
/**
 * @brief  Multicast membership: one group of socket, the socket still receives
 *         unicast datagrams.
 */
//==============================================================================
static bool test_multicast(void)
{
        bool ok = true;
        char buf[16];
        struct ip_mreq m = {.imr_multiaddr = NET_INET_IPv4(239, 1, 2, 3), .imr_interface = NET_INET_IPv4_ANY};
        struct ip_mreq other = {.imr_multiaddr = NET_INET_IPv4(239, 1, 2, 4),
                .imr_interface = NET_INET_IPv4_ANY};
        SOCKET *tcp = NULL;

        SOCKET *s = open_socket(NET_SOCKET_TYPE__DATAGRAM);
        CHECK(s != NULL, "socket_open()");
        CHECK((socket_setopt(s, IPPROTO_IP, IP_DROP_MEMBERSHIP, &m, sizeof(m)) != 0) and (errno == ENOENT),
                "drop of not joined group: %s", strerror(errno));
        CHECK(socket_setopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof(m)) == 0, "join: %s",
                strerror(errno));
        CHECK((socket_setopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof(m)) != 0) and (errno == EADDRINUSE),
                "the second join: %s", strerror(errno));
        CHECK((socket_setopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, &other, sizeof(other)) != 0) and
                        (errno == ENOSPC),
                "the second group: %s", strerror(errno));

        for (int i = 0; i < 2; i++) {
                CHECK(socket_sendto(s, "abc", 3, NET_FLAGS__NONE, &global->host, sizeof(global->host)) == 3,
                        "sendto: %s", strerror(errno));
                CHECK((socket_read(s, buf, sizeof(buf)) == 3) and (memcmp(buf, "ABC", 3) == 0),
                        "echo, joined socket: %s", strerror(errno));
        }

        CHECK(socket_setopt(s, IPPROTO_IP, IP_DROP_MEMBERSHIP, &m, sizeof(m)) == 0, "drop: %s",
                strerror(errno));
        CHECK(socket_setopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, &other, sizeof(other)) == 0,
                "join after drop: %s", strerror(errno));

        other.imr_multiaddr = NET_INET_IPv4(192, 168, 1, 1);
        CHECK((socket_setopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, &other, sizeof(other)) != 0) and
                        (errno == EINVAL),
                "not multicast address: %s", strerror(errno));

        tcp = open_socket(NET_SOCKET_TYPE__STREAM);
        CHECK((socket_setopt(tcp, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof(m)) != 0) and (errno == EINVAL),
                "stream socket: %s", strerror(errno));

cleanup:
        close_socket(&tcp);
        close_socket(&s);
        return ok;
}

//==============================================================================
/**
 * @brief  Raw socket: packets are received with IP header.
 */
//==============================================================================
static bool test_raw(void)
{
        bool ok = true;
        NET_INET_sockaddr_t from;
        u8_t req[1000] = {8, 0, 0, 0, 0x12, 0x34, 0, 1}; /* echo request */

        for (size_t i = 8; i < sizeof(req); i++) {
                req[i] = i;
        }

        u32_t sum = 0;
        for (size_t i = 0; i < sizeof(req); i += 2) {
                sum += (req[i] << 8) | req[i + 1];
        }
        sum = (sum & 0xFFFF) + (sum >> 16);
        sum = ~((sum & 0xFFFF) + (sum >> 16));
        req[2] = sum >> 8;
        req[3] = sum;

        SOCKET *s = socket_open(global->netname, NET_SOCKET_TYPE__RAW, NET_INET_PROTOCOL_ICMP);
        CHECK(s != NULL, "socket_open(ICMP): %s", strerror(errno));
        socket_set_recv_timeout(s, 3000);

        CHECK(socket_sendto(s, req, sizeof(req), NET_FLAGS__NONE, &global->host, sizeof(global->host)) ==
                        sizeof(req),
                "sendto: %s", strerror(errno));

        memset(global->rx, 0xEE, sizeof(req) + 40);
        int n = socket_recvfrom(s, global->rx, sizeof(global->rx), NET_FLAGS__NONE, &from, sizeof(from));
        CHECK(n == sizeof(req) + 20, "recvfrom: %d %s", n, strerror(errno));
        CHECK(from.addr == global->host.addr, "source %08X", (unsigned)from.addr);

        const u8_t *ip = global->rx;
        sum = 0;
        for (size_t i = 0; i < 20; i += 2) {
                sum += (ip[i] << 8) | ip[i + 1];
        }
        sum = (sum & 0xFFFF) + (sum >> 16);
        CHECK((ip[0] == 0x45) and (ip[9] == 1) and (((ip[2] << 8) | ip[3]) == n) and (sum == 0xFFFF),
                "IP header: %02X %u %04X", ip[0], ip[9], (unsigned)sum);
        CHECK((ip[20] == 0) and (memcmp(ip + 24, req + 4, sizeof(req) - 4) == 0), "echo reply");

        /* the rest of packet is dropped, buffer smaller than IP header */
        for (size_t len = 10; len <= 30; len += 20) {
                memset(global->rx, 0xEE, 64);
                CHECK(socket_sendto(s, req, sizeof(req), NET_FLAGS__NONE, &global->host,
                              sizeof(global->host)) == sizeof(req),
                        "sendto: %s", strerror(errno));
                n = socket_recvfrom(s, global->rx, len, NET_FLAGS__NONE, &from, sizeof(from));
                CHECK((n == (int)len) and (global->rx[0] == 0x45) and (global->rx[len] == 0xEE),
                        "part of packet: %d", n);
        }

        socket_set_recv_timeout(s, 200);
        n = socket_recvfrom(s, global->rx, sizeof(global->rx), NET_FLAGS__NONE, &from, sizeof(from));
        CHECK((n < 0) and (errno == ETIME), "no more packets: %d %s", n, strerror(errno));

cleanup:
        close_socket(&s);
        return ok;
}

//==============================================================================
/**
 * @brief  Run test.
 *
 * @param  name         name of test
 * @param  test         function
 */
//==============================================================================
static void run(const char *name, bool (*test)(void))
{
        global->executed++;
        printf("TEST %2u: %s... ", global->executed, name);
        if (test()) {
                puts("[SUCCESS]");
        } else {
                global->failed++;
                printf("[FAILURE]\n=> %s\n", global->msg);
        }
}

//==============================================================================
/**
 * @brief  Echo server: connections are accepted before data are read.
 *
 * @param  port         port
 * @param  count        number of connections
 *
 * @return Exit status.
 */
//==============================================================================
static int server(u16_t port, size_t count)
{
        SOCKET *conn[SOCKETS] = {NULL};
        NET_INET_sockaddr_t addr = {.addr = NET_INET_IPv4_ANY, .port = port};
        int status = EXIT_FAILURE;

        SOCKET *s = open_socket(NET_SOCKET_TYPE__STREAM);
        if (not s or (count > SOCKETS) or (socket_bind(s, &addr, sizeof(addr)) != 0) or
                (socket_listen(s) != 0)) {
                perror("listen");
                goto finish;
        }

        socket_set_recv_timeout(s, 15000);

        for (size_t i = 0; i < count; i++) {
                if (socket_accept(s, &conn[i]) != 0) {
                        perror("accept");
                        goto finish;
                }
                socket_set_recv_timeout(conn[i], 5000);
        }

        for (size_t i = 0; i < count; i++) {
                int n;
                while ((n = socket_read(conn[i], global->rx, sizeof(global->rx))) > 0) {
                        if (socket_write(conn[i], global->rx, n) != n) {
                                perror("send");
                                goto finish;
                        }
                }
                close_socket(&conn[i]);
        }

        printf("served: %u\n", (unsigned)count);
        status = EXIT_SUCCESS;

finish:
        for (size_t i = 0; i < SOCKETS; i++) {
                close_socket(&conn[i]);
        }
        close_socket(&s);
        return status;
}

//==============================================================================
/**
 * @brief  Wait for error of connection caused by loss of link.
 *
 * @return Exit status.
 */
//==============================================================================
static int link_loss(void)
{
        int n = -1;

        SOCKET *s = open_socket(NET_SOCKET_TYPE__STREAM);
        if (s and (socket_connect(s, &global->host, sizeof(global->host)) == 0)) {
                socket_set_recv_timeout(s, 15000);
                puts("connected");
                fflush(stdout);

                errno = 0;
                n = socket_read(s, global->rx, sizeof(global->rx));
        }
        printf("recv: %d (%s)\n", n, strerror(errno));

        /* ECONNABORTED means that the remote side finished the connection correctly */
        bool ok = (n < 0) and (errno == ECONNRESET);
        close_socket(&s);
        return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

//==============================================================================
/**
 * @brief  Main function.
 *
 * @param  argc         argument count
 * @param  argv         arguments
 *
 * @return Exit status.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        if ((argc == 5) and isstreq(argv[1], "server")) {
                global->netname = argv[2];
                return server(atoi(argv[3]), atoi(argv[4]));
        }

        unsigned a, b, c, d;
        if ((argc != 4) or not(isstreq(argv[1], "client") or isstreq(argv[1], "linkloss")) or
                (sscanf(argv[3], "%u.%u.%u.%u", &a, &b, &c, &d) != 4)) {
                fprintf(stderr, "Usage: %s <client|linkloss> <network> <address>\n", argv[0]);
                fprintf(stderr, "       %s server <network> <port> <connections>\n", argv[0]);
                return EXIT_FAILURE;
        }

        global->netname = argv[2];
        global->host.addr = NET_INET_IPv4(a, b, c, d);
        global->host.port = ECHO_PORT;

        if (isstreq(argv[1], "linkloss")) {
                return link_loss();
        }

        run("UDP: parts of datagram, size limit", test_datagram);
        run("TCP: receiving after shutdown(WR)", test_half_close);
        run("TCP: data bigger than buffers", test_window);
        run("Address errors, connection after error", test_errors);
        run("Socket options", test_options);
        run("multicast group", test_multicast);
        run("raw socket (ICMP)", test_raw);
        run("All sockets of device", test_all_sockets);

        printf("\nSUMMARY: executed: %u, passed: %u, failed: %u, skipped: 0\n", global->executed,
                global->executed - global->failed, global->failed);

        return global->failed ? EXIT_FAILURE : EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
