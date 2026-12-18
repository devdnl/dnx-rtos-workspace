/*==============================================================================
File    mdnsd.c

Author  Daniel Zorychta

Brief   mDNS responder (RFC 6762) and DNS-SD services (RFC 6763).

        Answers queries for HOST.local (A record, address of network interface)
        and announces services: PTR, SRV and TXT records (e.g. web page of the
        device found by browsers and service browsers). Records are announced at
        start and when the address changes, goodbye packets are sent at exit.
        Option -r resolves NAME.local of other devices (one-shot query).
        The socket joins the multicast group 224.0.0.251 by IP_ADD_MEMBERSHIP.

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
#include <ctype.h>
#include <errno.h>
#include <dnx/misc.h>
#include <dnx/net.h>
#include <dnx/os.h>
#include <dnx/thread.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define MDNS_ADDR       NET_INET_IPv4(224, 0, 0, 251)
#define MDNS_PORT       5353
#define PKT_SIZE        1024
#define MAX_SERVICES    8
#define NAME_SIZE       64
#define TTL_HOST        120
#define TTL_SERVICE     4500
#define RECV_TIMEOUT_MS 1000
#define RESOLVE_TIMEOUT 3000

#define TYPE_A      1
#define TYPE_PTR    12
#define TYPE_TXT    16
#define TYPE_SRV    33
#define TYPE_NSEC   47
#define TYPE_ANY    255
#define CLASS_IN    1
#define CLASS_FLUSH 0x8000 //!< cache flush bit of unique records
#define CLASS_QU    0x8000 //!< unicast response requested (question)

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
typedef struct {
        char instance[NAME_SIZE]; //!< instance name, e.g. "Controller"
        char type[32];            //!< service type, e.g. "_http._tcp"
        u16_t port;
        char txt[96]; //!< TXT strings separated by commas
} service_t;

typedef struct {
        u8_t *buf;
        size_t len;
        size_t size;
        bool overflow;
} pkt_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        u8_t rx[PKT_SIZE];
        u8_t tx[PKT_SIZE];
        char host[NAME_SIZE]; // host name (without .local)
        const char *netname;
        service_t service[MAX_SERVICES];
        int services;
        SOCKET *sock;
        NET_INET_IPv4_t addr; // announced address
        bool verbose;
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(mdnsd, STACK_DEPTH_MEDIUM);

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
        printf("Usage: %s [-v] [-n HOST] [-i NET] [-s SERVICE]...\n", name);
        printf("       %s [-i NET] -r NAME.local\n", name);
        printf("mDNS responder: HOST.local and DNS-SD services, until kill (TERM).\n");
        printf("  -n HOST     host name (default: name of system)\n");
        printf("  -i NET      network interface (default inet)\n");
        printf("  -s SERVICE  service 'INSTANCE,TYPE,PORT[,TXT]...', e.g.\n");
        printf("              -s 'Controller,_http._tcp,80,path=/'\n");
        printf("  -r NAME     resolve address of NAME.local and finish\n");
        printf("  -v          print received queries\n");
}

//==============================================================================
/**
 * @brief  Write bytes to packet.
 */
//==============================================================================
static void put(pkt_t *p, const void *data, size_t len)
{
        if ((p->len + len) > p->size) {
                p->overflow = true;
                return;
        }
        memcpy(p->buf + p->len, data, len);
        p->len += len;
}

static void put16(pkt_t *p, u16_t v)
{
        u8_t b[2] = {v >> 8, v & 0xFF};
        put(p, b, 2);
}

static void put32(pkt_t *p, u32_t v)
{
        u8_t b[4] = {v >> 24, (v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF};
        put(p, b, 4);
}

//==============================================================================
/**
 * @brief  Write domain name: labels of parts separated by dots (the first
 *         part can contain dots: instance name is one label).
 *
 * @param  p            packet
 * @param  first        first label (instance, can be NULL)
 * @param  rest         other labels separated by dots (e.g. "_http._tcp.local")
 */
//==============================================================================
static void put_name(pkt_t *p, const char *first, const char *rest)
{
        if (first) {
                u8_t n = min(strlen(first), (size_t)63);
                put(p, &n, 1);
                put(p, first, n);
        }

        while (rest and *rest) {
                const char *dot = strchr(rest, '.');
                size_t n = dot ? (size_t)(dot - rest) : strlen(rest);
                u8_t l = min(n, (size_t)63);
                put(p, &l, 1);
                put(p, rest, l);
                rest = dot ? dot + 1 : NULL;
        }

        u8_t zero = 0;
        put(p, &zero, 1);
}

//==============================================================================
/**
 * @brief  Write resource record header (name written by caller).
 *
 * @return Offset of RDLENGTH (filled by end_rdata()).
 */
//==============================================================================
static size_t put_rr(pkt_t *p, u16_t type, u16_t cls, u32_t ttl)
{
        put16(p, type);
        put16(p, cls);
        put32(p, ttl);
        size_t off = p->len;
        put16(p, 0);
        return off;
}

static void end_rdata(pkt_t *p, size_t off)
{
        if (not p->overflow) {
                u16_t n = p->len - off - 2;
                p->buf[off] = n >> 8;
                p->buf[off + 1] = n & 0xFF;
        }
}

//==============================================================================
/**
 * @brief  Read name from packet (compression pointers supported).
 *
 * @param  pkt          packet
 * @param  len          packet length
 * @param  off          offset (moved after the name)
 * @param  out          name (labels separated by dots, lower case)
 * @param  size         size of out
 *
 * @return true on success.
 */
//==============================================================================
static bool get_name(const u8_t *pkt, size_t len, size_t *off, char *out, size_t size)
{
        size_t o = *off;
        size_t n = 0;
        bool jumped = false;
        int hops = 0;

        out[0] = '\0';

        while (o < len) {
                u8_t l = pkt[o];

                if (l == 0) {
                        if (not jumped) {
                                *off = o + 1;
                        }
                        out[n] = '\0';
                        return true;
                }

                if ((l & 0xC0) == 0xC0) {
                        if ((o + 1 >= len) or (++hops > 8)) {
                                return false;
                        }
                        if (not jumped) {
                                *off = o + 2;
                        }
                        o = ((l & 0x3F) << 8) | pkt[o + 1];
                        jumped = true;
                        continue;
                }

                if ((o + 1 + l > len) or (n + l + 2 > size)) {
                        return false;
                }

                if (n) {
                        out[n++] = '.';
                }
                for (u8_t i = 0; i < l; i++) {
                        out[n++] = tolower(pkt[o + 1 + i]);
                }
                o += 1 + l;
        }

        return false;
}

//==============================================================================
/**
 * @brief  Compare names (case insensitive).
 */
//==============================================================================
static bool name_eq(const char *a, const char *b1, const char *b2)
{
        char full[2 * NAME_SIZE + 40];
        snprintf(full, sizeof(full), b1 ? "%s.%s" : "%s%s", b1 ? b1 : "", b2);
        return strcasecmp(a, full) == 0;
}

//==============================================================================
/**
 * @brief  Read address of network interface.
 *
 * @return Address (0: not configured).
 */
//==============================================================================
static NET_INET_IPv4_t interface_address(void)
{
        NET_family_t family;
        NET_INET_status_t st;
        if ((ifstatus(global->netname, &family, &st, sizeof(st)) == 0) and (family == NET_FAMILY__INET) and
                ((st.state == NET_INET_STATE__STATIC_IP) or (st.state == NET_INET_STATE__DHCP_CONFIGURED))) {
                return st.address;
        }
        return 0;
}

//==============================================================================
/**
 * @brief  Add A record of host.
 */
//==============================================================================
static void add_host(pkt_t *p, u32_t ttl)
{
        char name[NAME_SIZE + 8];
        snprintf(name, sizeof(name), "%s.local", global->host);
        put_name(p, NULL, name);
        size_t off = put_rr(p, TYPE_A, CLASS_IN | CLASS_FLUSH, ttl);
        put32(p, global->addr);
        end_rdata(p, off);
}

//==============================================================================
/**
 * @brief  Add NSEC record of host: only A record exists (negative response
 *         for AAAA and other types, RFC 6762 6.1).
 */
//==============================================================================
static void add_host_nsec(pkt_t *p, u32_t ttl)
{
        char name[NAME_SIZE + 8];
        snprintf(name, sizeof(name), "%s.local", global->host);
        put_name(p, NULL, name);
        size_t off = put_rr(p, TYPE_NSEC, CLASS_IN | CLASS_FLUSH, ttl);
        put_name(p, NULL, name);                   // next domain name: own name
        static const u8_t bitmap[] = {0, 1, 0x40}; // window 0, 1 byte, type A (1)
        put(p, bitmap, sizeof(bitmap));
        end_rdata(p, off);
}

//==============================================================================
/**
 * @brief  Add records of service.
 *
 * @param  p            packet
 * @param  s            service
 * @param  ptr          add PTR record
 * @param  srv          add SRV and TXT records
 * @param  ttl          time to live (0: goodbye)
 * @param  count        number of added records (incremented)
 */
//==============================================================================
static void add_service(pkt_t *p, const service_t *s, bool ptr, bool srv, u32_t ttl, u16_t *count)
{
        char type[48];
        snprintf(type, sizeof(type), "%s.local", s->type);

        if (ptr) {
                put_name(p, NULL, type);
                size_t off = put_rr(p, TYPE_PTR, CLASS_IN, ttl);
                put_name(p, s->instance, type);
                end_rdata(p, off);
                (*count)++;
        }

        if (srv) {
                char host[NAME_SIZE + 8];
                snprintf(host, sizeof(host), "%s.local", global->host);

                put_name(p, s->instance, type);
                size_t off = put_rr(p, TYPE_SRV, CLASS_IN | CLASS_FLUSH, ttl ? TTL_HOST : 0);
                put16(p, 0); // priority
                put16(p, 0); // weight
                put16(p, s->port);
                put_name(p, NULL, host);
                end_rdata(p, off);
                (*count)++;

                put_name(p, s->instance, type);
                off = put_rr(p, TYPE_TXT, CLASS_IN | CLASS_FLUSH, ttl);
                const char *t = s->txt;
                if (*t == '\0') {
                        u8_t zero = 0; // empty TXT: one zero length string
                        put(p, &zero, 1);
                }
                while (*t) {
                        const char *comma = strchr(t, ',');
                        size_t n = comma ? (size_t)(comma - t) : strlen(t);
                        u8_t l = min(n, (size_t)255);
                        put(p, &l, 1);
                        put(p, t, l);
                        t = comma ? comma + 1 : t + n;
                }
                end_rdata(p, off);
                (*count)++;
        }
}

//==============================================================================
/**
 * @brief  Send packet.
 *
 * @param  p            packet
 * @param  to           destination (NULL: multicast group)
 */
//==============================================================================
static void send_packet(pkt_t *p, const NET_INET_sockaddr_t *to)
{
        if (p->overflow) {
                fprintf(stderr, "mdnsd: response too big\n");
                return;
        }

        NET_INET_sockaddr_t group = {.addr = MDNS_ADDR, .port = MDNS_PORT};
        socket_sendto(global->sock, p->buf, p->len, NET_FLAGS__COPY, to ? to : &group, sizeof(group));
}

//==============================================================================
/**
 * @brief  Start response packet.
 */
//==============================================================================
static void start_response(pkt_t *p, u16_t id)
{
        p->buf = global->tx;
        p->size = sizeof(global->tx);
        p->len = 0;
        p->overflow = false;

        put16(p, id);
        put16(p, 0x8400); // response, authoritative
        put16(p, 0);      // questions
        put16(p, 0);      // answers (set later)
        put16(p, 0);
        put16(p, 0);
}

static void set_answers(pkt_t *p, u16_t answers)
{
        p->buf[6] = answers >> 8;
        p->buf[7] = answers & 0xFF;
}

static void set_additional(pkt_t *p, u16_t additional)
{
        p->buf[10] = additional >> 8;
        p->buf[11] = additional & 0xFF;
}

//==============================================================================
/**
 * @brief  Announce all records (ttl 0: goodbye).
 *
 * @param  ttl          time to live of host record
 */
//==============================================================================
static void announce(u32_t ttl)
{
        pkt_t p;
        start_response(&p, 0);

        u16_t n = 2;
        add_host(&p, ttl);
        add_host_nsec(&p, ttl);

        for (int i = 0; i < global->services; i++) {
                add_service(&p, &global->service[i], true, true, ttl ? TTL_SERVICE : 0, &n);
        }

        set_answers(&p, n);
        send_packet(&p, NULL);
}

//==============================================================================
/**
 * @brief  Handle received query.
 *
 * @param  len          length of packet
 * @param  from         sender
 */
//==============================================================================
static void handle_query(size_t len, const NET_INET_sockaddr_t *from)
{
        const u8_t *q = global->rx;
        if (len < 12) {
                return;
        }

        u16_t id = (q[0] << 8) | q[1];
        u16_t flags = (q[2] << 8) | q[3];
        u16_t qd = (q[4] << 8) | q[5];

        if (flags & 0x8000) {
                return; // response of other responder
        }

        pkt_t p;
        start_response(&p, 0);
        u16_t answers = 0;
        bool host_a = false;                      // A record of host in answers
        bool host_nsec = false;                   // NSEC record of host in answers
        bool unicast = (from->port != MDNS_PORT); // legacy unicast query (RFC 6762 6.7)
        size_t off = 12;
        char name[2 * NAME_SIZE + 40];

        /* legacy query: question repeated and ID of query used */
        if (unicast) {
                p.buf[0] = id >> 8;
                p.buf[1] = id & 0xFF;
        }

        for (u16_t i = 0; i < qd; i++) {
                if (not get_name(q, len, &off, name, sizeof(name)) or (off + 4 > len)) {
                        return;
                }

                u16_t type = (q[off] << 8) | q[off + 1];
                u16_t cls = (q[off + 2] << 8) | q[off + 3];
                off += 4;

                if ((cls & ~CLASS_QU) != CLASS_IN) {
                        continue;
                }

                if (cls & CLASS_QU) {
                        unicast = true;
                }

                if (global->verbose) {
                        printf("mdnsd: query %s type %u from %u.%u.%u.%u\n", name, type,
                                NET_INET_IPv4_a(from->addr), NET_INET_IPv4_b(from->addr),
                                NET_INET_IPv4_c(from->addr), NET_INET_IPv4_d(from->addr));
                }

                if (name_eq(name, global->host, "local") and global->addr) {
                        if (((type == TYPE_A) or (type == TYPE_ANY)) and not host_a) {
                                add_host(&p, TTL_HOST);
                                host_a = true;
                                answers++;
                        }

                        /* other types (AAAA): negative response, the client does not wait for timeout */
                        if ((type != TYPE_A) and not host_nsec) {
                                add_host_nsec(&p, TTL_HOST);
                                host_nsec = true;
                                answers++;
                        }
                }

                if (((type == TYPE_PTR) or (type == TYPE_ANY)) and
                        name_eq(name, NULL, "_services._dns-sd._udp.local")) {
                        for (int s = 0; s < global->services; s++) {
                                char type_name[48];
                                snprintf(type_name, sizeof(type_name), "%s.local", global->service[s].type);
                                put_name(&p, NULL, "_services._dns-sd._udp.local");
                                size_t o = put_rr(&p, TYPE_PTR, CLASS_IN, TTL_SERVICE);
                                put_name(&p, NULL, type_name);
                                end_rdata(&p, o);
                                answers++;
                        }
                }

                for (int s = 0; s < global->services; s++) {
                        const service_t *sv = &global->service[s];

                        if (((type == TYPE_PTR) or (type == TYPE_ANY)) and name_eq(name, sv->type, "local")) {
                                add_service(&p, sv, true, true, TTL_SERVICE, &answers);
                        } else if (((type == TYPE_SRV) or (type == TYPE_TXT) or (type == TYPE_ANY))) {
                                char inst[2 * NAME_SIZE + 40];
                                snprintf(inst, sizeof(inst), "%s.%s.local", sv->instance, sv->type);
                                if (strcasecmp(name, inst) == 0) {
                                        add_service(&p, sv, false, true, TTL_SERVICE, &answers);
                                }
                        }
                }
        }

        if (answers) {
                /* additional records: A with NSEC and NSEC with A (RFC 6762 6.2) */
                u16_t additional = 0;
                if (host_a and not host_nsec) {
                        add_host_nsec(&p, TTL_HOST);
                        additional++;
                } else if (host_nsec and not host_a) {
                        add_host(&p, TTL_HOST);
                        additional++;
                }

                set_answers(&p, answers);
                set_additional(&p, additional);
                send_packet(&p, unicast ? from : NULL);
        }
}

//==============================================================================
/**
 * @brief  Resolve NAME.local (one-shot query, unicast response).
 *
 * @param  name         name
 *
 * @return Exit status.
 */
//==============================================================================
static int resolve(const char *name)
{
        global->sock = socket_open(global->netname, NET_SOCKET_TYPE__DATAGRAM, 0);
        if (not global->sock) {
                fprintf(stderr, "mdnsd: socket: %s\n", strerror(errno));
                return EXIT_FAILURE;
        }

        socket_set_recv_timeout(global->sock, 250);

        pkt_t p = {.buf = global->tx, .size = sizeof(global->tx)};
        put16(&p, 0x1234);
        put16(&p, 0);
        put16(&p, 1);
        put16(&p, 0);
        put16(&p, 0);
        put16(&p, 0);
        put_name(&p, NULL, name);
        put16(&p, TYPE_A);
        put16(&p, CLASS_IN | CLASS_QU);

        int ret = EXIT_FAILURE;
        u32_t t0 = get_uptime_ms();
        u32_t sent = 0;

        while (((u32_t)get_uptime_ms() - t0) < RESOLVE_TIMEOUT) {
                if (((u32_t)get_uptime_ms() - sent) >= 1000) {
                        send_packet(&p, NULL);
                        sent = get_uptime_ms();
                }

                NET_INET_sockaddr_t from;
                int n = socket_recvfrom(global->sock, global->rx, sizeof(global->rx), NET_FLAGS__NONE, &from,
                        sizeof(from));
                if ((n < 12) or not(global->rx[2] & 0x80)) {
                        continue;
                }

                const u8_t *r = global->rx;
                size_t off = 12;
                u16_t qd = (r[4] << 8) | r[5];
                u16_t an = (r[6] << 8) | r[7];
                char rname[2 * NAME_SIZE + 40];

                for (u16_t i = 0; i < qd; i++) {
                        if (not get_name(r, n, &off, rname, sizeof(rname))) {
                                break;
                        }
                        off += 4;
                }

                for (u16_t i = 0; i < an; i++) {
                        if (not get_name(r, n, &off, rname, sizeof(rname)) or (off + 10 > (size_t)n)) {
                                break;
                        }
                        u16_t type = (r[off] << 8) | r[off + 1];
                        u16_t rdlen = (r[off + 8] << 8) | r[off + 9];
                        off += 10;
                        if ((type == TYPE_A) and (rdlen == 4) and (off + 4 <= (size_t)n) and
                                (strcasecmp(rname, name) == 0)) {
                                printf("%s %u.%u.%u.%u\n", name, r[off], r[off + 1], r[off + 2], r[off + 3]);
                                ret = EXIT_SUCCESS;
                                break;
                        }
                        off += rdlen;
                }

                if (ret == EXIT_SUCCESS) {
                        break;
                }
        }

        if (ret != EXIT_SUCCESS) {
                fprintf(stderr, "mdnsd: %s: not found\n", name);
        }

        socket_close(global->sock);

        return ret;
}

//==============================================================================
/**
 * @brief  Parse service argument.
 *
 * @param  arg          'INSTANCE,TYPE,PORT[,TXT]...'
 *
 * @return true on success.
 */
//==============================================================================
static bool parse_service(const char *arg)
{
        if (global->services >= MAX_SERVICES) {
                return false;
        }

        service_t *s = &global->service[global->services];
        const char *c1 = strchr(arg, ',');
        const char *c2 = c1 ? strchr(c1 + 1, ',') : NULL;
        if (not c1 or not c2 or (c1 == arg) or ((size_t)(c1 - arg) >= sizeof(s->instance)) or
                ((size_t)(c2 - c1 - 1) >= sizeof(s->type)) or (c2 == c1 + 1)) {
                return false;
        }

        memcpy(s->instance, arg, c1 - arg);
        memcpy(s->type, c1 + 1, c2 - c1 - 1);

        char *end;
        unsigned long port = strtoul(c2 + 1, &end, 10);
        if ((end == c2 + 1) or (port == 0) or (port > 65535) or ((*end != ',') and (*end != '\0'))) {
                return false;
        }
        s->port = port;

        if (*end == ',') {
                strlcpy(s->txt, end + 1, sizeof(s->txt));
        }

        if ((strncmp(s->type, "_", 1) != 0) or not(strstr(s->type, "._tcp") or strstr(s->type, "._udp"))) {
                return false;
        }

        global->services++;
        return true;
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        const char *query = NULL;
        global->netname = "inet";

        for (int i = 1; i < argc; i++) {
                const char *a = argv[i];

                if (isstreq(a, "-n") and (i + 1 < argc)) {
                        strlcpy(global->host, argv[++i], sizeof(global->host));
                } else if (isstreq(a, "-i") and (i + 1 < argc)) {
                        global->netname = argv[++i];
                } else if (isstreq(a, "-s") and (i + 1 < argc)) {
                        if (not parse_service(argv[++i])) {
                                fprintf(stderr,
                                        "mdnsd: invalid service '%s' (INSTANCE,_TYPE._tcp,PORT[,TXT]...)\n",
                                        argv[i]);
                                return EXIT_FAILURE;
                        }
                } else if (isstreq(a, "-r") and (i + 1 < argc)) {
                        query = argv[++i];
                } else if (isstreq(a, "-v")) {
                        global->verbose = true;
                } else if (isstreq(a, "-h") or isstreq(a, "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else {
                        fprintf(stderr, "mdnsd: invalid option '%s' (-h: help)\n", a);
                        return EXIT_FAILURE;
                }
        }

        if (query) {
                return resolve(query);
        }

        if ((global->host[0] == '\0') and
                ((get_host_name(global->host, sizeof(global->host)) != 0) or (global->host[0] == '\0'))) {
                strlcpy(global->host, "dnx", sizeof(global->host));
        }

        /* name of host is one label */
        for (char *c = global->host; *c; c++) {
                if ((*c == '.') or (*c == ' ')) {
                        *c = '-';
                }
        }

        global->sock = socket_open(global->netname, NET_SOCKET_TYPE__DATAGRAM, 0);
        if (not global->sock) {
                fprintf(stderr, "mdnsd: socket: %s\n", strerror(errno));
                return EXIT_FAILURE;
        }

        /* queries to the group and unicast queries to port 5353 of interface */
        NET_INET_sockaddr_t addr = {.addr = NET_INET_IPv4_ANY, .port = MDNS_PORT};
        if (socket_bind(global->sock, &addr, sizeof(addr)) != 0) {
                fprintf(stderr, "mdnsd: bind port %u: %s\n", MDNS_PORT, strerror(errno));
                socket_close(global->sock);
                return EXIT_FAILURE;
        }

        struct ip_mreq mreq = {.imr_multiaddr = MDNS_ADDR, .imr_interface = NET_INET_IPv4_ANY};
        if (socket_setopt(global->sock, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq)) != 0) {
                fprintf(stderr, "mdnsd: multicast group 224.0.0.251: %s\n", strerror(errno));
                socket_close(global->sock);
                return EXIT_FAILURE;
        }

        socket_set_recv_timeout(global->sock, RECV_TIMEOUT_MS);

        int announcements = 0;
        u32_t last_announce = 0;

        while (not process_is_terminate_requested()) {
                /* address of interface (DHCP): records announced again after change */
                NET_INET_IPv4_t a = interface_address();
                if (a != global->addr) {
                        global->addr = a;
                        announcements = a ? 2 : 0;
                        last_announce = get_uptime_ms() - 1000;
                }

                if (announcements and (((u32_t)get_uptime_ms() - last_announce) >= 1000)) {
                        announce(TTL_HOST);
                        announcements--;
                        last_announce = get_uptime_ms();
                }

                NET_INET_sockaddr_t from;
                int n = socket_recvfrom(global->sock, global->rx, sizeof(global->rx), NET_FLAGS__NONE, &from,
                        sizeof(from));
                if ((n > 0) and global->addr) {
                        handle_query(n, &from);
                }
        }

        if (global->addr) {
                announce(0);
        }

        socket_close(global->sock);

        return EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
