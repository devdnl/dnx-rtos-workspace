/*==============================================================================
File    sockopttest.c

Author  Daniel Zorychta

Brief   Test of socket options (setsockopt(), getsockopt()) of INET and UDS
        networks: SO_TYPE, timeouts, SO_RCVBUF, SO_KEEPALIVE, TCP_NODELAY,
        TCP_KEEPIDLE, multicast groups, not supported options.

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
#include <dnx/thread.h>

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        unsigned executed;
        unsigned failed;
        unsigned skipped;
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(sockopttest, STACK_DEPTH_LOW);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  Count and print result of check.
 *
 * @param  ok           result
 * @param  name         name of check
 */
//==============================================================================
static void check(bool ok, const char *name)
{
        global->executed++;
        if (not ok) {
                global->failed++;
        }
        printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
}

//==============================================================================
/**
 * @brief  Function call failed with selected errno.
 */
//==============================================================================
static bool fails(int result, int err)
{
        return (result == -1) and (errno == err);
}

//==============================================================================
/**
 * @brief  Get integer option.
 *
 * @return Value or -12345 on error.
 */
//==============================================================================
static int get_int(SOCKET *s, int level, int opt)
{
        int v = 0;
        socklen_t len = sizeof(v);
        if ((socket_getopt(s, level, opt, &v, &len) != 0) or (len != sizeof(int))) {
                return -12345;
        }
        return v;
}

//==============================================================================
/**
 * @brief  Set integer option.
 */
//==============================================================================
static int set_int(SOCKET *s, int level, int opt, int v)
{
        return socket_setopt(s, level, opt, &v, sizeof(v));
}

//==============================================================================
/**
 * @brief  Timeouts: struct timeval, 0 = no limit, < 1 ms = no waiting.
 */
//==============================================================================
static void test_timeouts(SOCKET *s, const char *net)
{
        char name[64];
        struct timeval tv = {.tv_sec = 1, .tv_usec = 500000};
        struct timeval rd = {0};
        socklen_t len = sizeof(rd);

        snprintf(name, sizeof(name), "%s: SO_RCVTIMEO 1.5 s", net);
        check((socket_setopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) == 0) and
                        (socket_getopt(s, SOL_SOCKET, SO_RCVTIMEO, &rd, &len) == 0) and (rd.tv_sec == 1) and
                        (rd.tv_usec == 500000) and (len == sizeof(rd)),
                name);

        tv.tv_sec = 0;
        tv.tv_usec = 0;
        len = sizeof(rd);
        snprintf(name, sizeof(name), "%s: SO_SNDTIMEO 0: no limit", net);
        check((socket_setopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) == 0) and
                        (socket_getopt(s, SOL_SOCKET, SO_SNDTIMEO, &rd, &len) == 0) and (rd.tv_sec == 0) and
                        (rd.tv_usec == 0),
                name);

        len = sizeof(rd);
        snprintf(name, sizeof(name), "%s: socket_set_recv_timeout(0): no waiting", net);
        check((socket_set_recv_timeout(s, 0) == 0) and
                        (socket_getopt(s, SOL_SOCKET, SO_RCVTIMEO, &rd, &len) == 0) and (rd.tv_sec == 0) and
                        (rd.tv_usec > 0) and (rd.tv_usec < 1000),
                name);

        snprintf(name, sizeof(name), "%s: SO_RCVTIMEO: small value size EINVAL", net);
        check(fails(socket_setopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, 4), EINVAL), name);
}

//==============================================================================
/**
 * @brief  Wait for configured network "inet".
 *
 * @return true when network is ready.
 */
//==============================================================================
static bool inet_ready(void)
{
        for (int i = 0; i < 100; i++) {
                NET_family_t family;
                NET_INET_status_t st;
                if ((ifstatus("inet", &family, &st, sizeof(st)) == 0) and
                        ((st.state == NET_INET_STATE__STATIC_IP) or
                                (st.state == NET_INET_STATE__DHCP_CONFIGURED))) {
                        return true;
                }
                msleep(100);
        }
        return false;
}

//==============================================================================
/**
 * @brief  Options of INET sockets.
 */
//==============================================================================
static void test_inet(void)
{
        SOCKET *udp = socket_open("inet", NET_SOCKET_TYPE__DATAGRAM, 0);
        SOCKET *tcp = socket_open("inet", NET_SOCKET_TYPE__STREAM, 0);
        check(udp and tcp, "inet: create UDP and TCP socket");
        if (not udp or not tcp) {
                return;
        }

        check(get_int(udp, SOL_SOCKET, SO_TYPE) == SOCK_DGRAM, "inet: SO_TYPE of UDP: SOCK_DGRAM");
        check(get_int(tcp, SOL_SOCKET, SO_TYPE) == SOCK_STREAM, "inet: SO_TYPE of TCP: SOCK_STREAM");
        check(fails(set_int(udp, SOL_SOCKET, SO_TYPE, 1), EINVAL), "inet: SO_TYPE is read only");
        check(get_int(tcp, SOL_SOCKET, SO_ERROR) == 0, "inet: SO_ERROR of new socket: 0");

        test_timeouts(udp, "inet");

        /* receive timeout is used */
        NET_INET_sockaddr_t any = {.addr = NET_INET_IPv4_ANY, .port = 0};
        socket_bind(udp, &any, sizeof(any));
        socket_set_recv_timeout(udp, 200);
        u32_t t0 = get_uptime_ms();
        char buf[4];
        int n = socket_recv(udp, buf, sizeof(buf), NET_FLAGS__NONE);
        u32_t dt = get_uptime_ms() - t0;
        check((n < 0) and (dt >= 150) and (dt < 2000), "inet: recv finished by SO_RCVTIMEO 200 ms");

        /* TCP options */
        check(get_int(tcp, IPPROTO_TCP, TCP_NODELAY) == 1, "inet: TCP_NODELAY default 1");
        check((set_int(tcp, IPPROTO_TCP, TCP_NODELAY, 0) == 0) and
                        (get_int(tcp, IPPROTO_TCP, TCP_NODELAY) == 0),
                "inet: TCP_NODELAY 0");
        check((set_int(tcp, SOL_SOCKET, SO_KEEPALIVE, 1) == 0) and
                        (get_int(tcp, SOL_SOCKET, SO_KEEPALIVE) == 1),
                "inet: SO_KEEPALIVE 1");
        check((set_int(tcp, IPPROTO_TCP, TCP_KEEPIDLE, 30) == 0) and
                        (get_int(tcp, IPPROTO_TCP, TCP_KEEPIDLE) == 30),
                "inet: TCP_KEEPIDLE 30 s");
        check(fails(set_int(tcp, IPPROTO_TCP, TCP_KEEPIDLE, 0), EINVAL), "inet: TCP_KEEPIDLE 0: EINVAL");
        int r = set_int(tcp, IPPROTO_TCP, TCP_KEEPINTVL, 5);
        check((r == 0) ? (get_int(tcp, IPPROTO_TCP, TCP_KEEPINTVL) == 5) : (errno == ENOPROTOOPT),
                "inet: TCP_KEEPINTVL (or ENOPROTOOPT without LWIP_TCP_KEEPALIVE)");
        check(fails(set_int(udp, IPPROTO_TCP, TCP_NODELAY, 1), EINVAL),
                "inet: TCP option of UDP socket: EINVAL");

        /* receive buffer */
        check((set_int(udp, SOL_SOCKET, SO_RCVBUF, 1000) == 0) and
                        (get_int(udp, SOL_SOCKET, SO_RCVBUF) == 1000),
                "inet: SO_RCVBUF of UDP 1000");
        check(get_int(tcp, SOL_SOCKET, SO_RCVBUF) > 0, "inet: SO_RCVBUF of TCP (window)");
        check(fails(set_int(tcp, SOL_SOCKET, SO_RCVBUF, 1000), ENOTSUP),
                "inet: SO_RCVBUF of TCP is fixed: ENOTSUP");

        /* multicast groups */
        struct ip_mreq m = {.imr_multiaddr = NET_INET_IPv4(239, 1, 2, 3), .imr_interface = NET_INET_IPv4_ANY};
        check(socket_setopt(udp, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof(m)) == 0,
                "inet: IP_ADD_MEMBERSHIP");
        check(fails(socket_setopt(udp, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof(m)), EADDRINUSE),
                "inet: the same group again: EADDRINUSE");
        check(socket_setopt(udp, IPPROTO_IP, IP_DROP_MEMBERSHIP, &m, sizeof(m)) == 0,
                "inet: IP_DROP_MEMBERSHIP");
        check(fails(socket_setopt(udp, IPPROTO_IP, IP_DROP_MEMBERSHIP, &m, sizeof(m)), ENOENT),
                "inet: drop of not joined group: ENOENT");

        bool ok = true;
        for (int i = 0; i < 4; i++) {
                m.imr_multiaddr = NET_INET_IPv4(239, 1, 2, 10 + i);
                ok = ok and (socket_setopt(udp, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof(m)) == 0);
        }
        m.imr_multiaddr = NET_INET_IPv4(239, 1, 2, 20);
        check(ok and fails(socket_setopt(udp, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof(m)), ENOSPC),
                "inet: 4 groups of socket, the fifth: ENOSPC");

        m.imr_multiaddr = NET_INET_IPv4(192, 168, 1, 1);
        check(fails(socket_setopt(udp, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof(m)), EINVAL),
                "inet: not multicast address: EINVAL");
        m.imr_multiaddr = NET_INET_IPv4(239, 1, 2, 3);
        check(fails(socket_setopt(tcp, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof(m)), EINVAL),
                "inet: group of TCP socket: EINVAL");
        check(fails(socket_setopt(udp, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, 4), EINVAL),
                "inet: small value size: EINVAL");
        check(fails(set_int(udp, IPPROTO_IP, 12345, 1), ENOPROTOOPT), "inet: unknown option: ENOPROTOOPT");

        int v;
        socklen_t len = 2;
        check(fails(getsockopt(socket_fileno(udp), SOL_SOCKET, SO_TYPE, &v, &len), EINVAL),
                "inet: getsockopt with small buffer: EINVAL");

        /* groups are left at close (joined again by new socket) */
        socket_close(udp);
        udp = socket_open("inet", NET_SOCKET_TYPE__DATAGRAM, 0);
        m.imr_multiaddr = NET_INET_IPv4(239, 1, 2, 10);
        check(udp and (socket_setopt(udp, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof(m)) == 0),
                "inet: group joined by new socket after close");

        socket_close(udp);
        socket_close(tcp);
}

//==============================================================================
/**
 * @brief  Options of UDS sockets (common options, others not supported).
 */
//==============================================================================
static void test_uds(void)
{
        SOCKET *s = socket_open("unix", NET_SOCKET_TYPE__STREAM, 0);
        check(s != NULL, "unix: create socket");
        if (not s) {
                return;
        }

        check(get_int(s, SOL_SOCKET, SO_TYPE) == SOCK_STREAM, "unix: SO_TYPE: SOCK_STREAM");
        test_timeouts(s, "unix");
        check(fails(set_int(s, IPPROTO_TCP, TCP_NODELAY, 1), ENOPROTOOPT), "unix: TCP_NODELAY: ENOPROTOOPT");

        socket_close(s);
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        (void)argc;
        (void)argv;

        check(fails(setsockopt(-1, SOL_SOCKET, SO_RCVBUF, &argc, sizeof(int)), EBADF) or
                        fails(setsockopt(-1, SOL_SOCKET, SO_RCVBUF, &argc, sizeof(int)), EINVAL),
                "invalid descriptor");

        test_uds();

        if (inet_ready()) {
                test_inet();
        } else {
                printf("SKIP: inet network not configured\n");
                global->skipped++;
        }

        printf("\nSUMMARY: executed: %u, passed: %u, failed: %u, skipped: %u\n", global->executed,
                global->executed - global->failed, global->failed, global->skipped);

        return global->failed ? EXIT_FAILURE : EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
