/*==============================================================================
File    wg.c

Author  Daniel Zorychta

Brief   WireGuard tool: creates keys and shows status of peers. Interface is
        configured by netmgr. Commands work as in the tool wg of Linux:

        wg genkey > /mnt/conf/wg0.key          create private key
        wg pubkey < /mnt/conf/wg0.key          calculate public key
        wg genpsk > /mnt/conf/wg0-phone.psk    create preshared key
        wg [show [<network>]]                  status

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
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>
#include <dnx/misc.h>
#include <dnx/net.h>
#include <dnx/os.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define KEY_LEN     32
#define KEY_STR_LEN 45 /* base64 with terminator */
#define MAX_PEERS   64

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
/* field element 2^255 - 19: 16 limbs of 16 bits */
typedef i64_t gf_t[16];

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        char *network[16];
        gf_t t[7]; /* X25519: a, b, c, d, e, f, x (stack is small) */
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(wg, STACK_SIZE_1K5);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  Reduce limbs of field element to 16 bits.
 *
 * @param  o            element
 */
//==============================================================================
static void gf_carry(gf_t o)
{
        for (size_t i = 0; i < 16; i++) {
                o[i] += (1LL << 16);
                i64_t c = o[i] >> 16;
                o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
                o[i] -= c << 16;
        }
}

//==============================================================================
/**
 * @brief  Swap elements in constant time.
 *
 * @param  p            element
 * @param  q            element
 * @param  swap         1: swap, 0: no change
 */
//==============================================================================
static void gf_swap(gf_t p, gf_t q, int swap)
{
        i64_t mask = ~(cast(i64_t, swap) - 1);
        for (size_t i = 0; i < 16; i++) {
                i64_t t = mask & (p[i] ^ q[i]);
                p[i] ^= t;
                q[i] ^= t;
        }
}

//==============================================================================
/**
 * @brief  Add or subtract elements.
 *
 * @param  o            result
 * @param  a            element
 * @param  b            element
 * @param  sign         1: a + b, -1: a - b
 */
//==============================================================================
static void gf_add(gf_t o, const gf_t a, const gf_t b, int sign)
{
        for (size_t i = 0; i < 16; i++) {
                o[i] = a[i] + (sign * b[i]);
        }
}

//==============================================================================
/**
 * @brief  Multiply elements.
 *
 * @param  o            result
 * @param  a            element
 * @param  b            element
 */
//==============================================================================
static void gf_mul(gf_t o, const gf_t a, const gf_t b)
{
        i64_t t[31];
        memset(t, 0, sizeof(t));

        for (size_t i = 0; i < 16; i++) {
                for (size_t j = 0; j < 16; j++) {
                        t[i + j] += a[i] * b[j];
                }
        }

        for (size_t i = 0; i < 15; i++) {
                t[i] += 38 * t[i + 16];
        }

        memcpy(o, t, sizeof(gf_t));
        gf_carry(o);
        gf_carry(o);
}

//==============================================================================
/**
 * @brief  Convert element to bytes (reduced modulo 2^255 - 19).
 *
 * @param  o            bytes
 * @param  n            element (changed)
 */
//==============================================================================
static void gf_pack(u8_t o[KEY_LEN], gf_t n)
{
        gf_t m;

        gf_carry(n);
        gf_carry(n);
        gf_carry(n);

        for (size_t j = 0; j < 2; j++) {
                m[0] = n[0] - 0xFFED;
                for (size_t i = 1; i < 15; i++) {
                        m[i] = n[i] - 0xFFFF - ((m[i - 1] >> 16) & 1);
                        m[i - 1] &= 0xFFFF;
                }
                m[15] = n[15] - 0x7FFF - ((m[14] >> 16) & 1);
                int b = (m[15] >> 16) & 1;
                m[14] &= 0xFFFF;
                gf_swap(n, m, 1 - b);
        }

        for (size_t i = 0; i < 16; i++) {
                o[2 * i] = n[i] & 0xFF;
                o[(2 * i) + 1] = (n[i] >> 8) & 0xFF;
        }
}

//==============================================================================
/**
 * @brief  Calculate public key: X25519 (RFC 7748) of private key and base point
 *         9, compact arithmetic of TweetNaCl (public domain).
 *
 * @param  pub          public key
 * @param  priv         private key
 */
//==============================================================================
static void calculate_public_key(u8_t pub[KEY_LEN], const u8_t priv[KEY_LEN])
{
        static const gf_t A24 = {0xDB41, 1};
        static const gf_t BASE = {9};

        i64_t *a = global->t[0];
        i64_t *b = global->t[1];
        i64_t *c = global->t[2];
        i64_t *d = global->t[3];
        i64_t *e = global->t[4];
        i64_t *f = global->t[5];

        u8_t z[KEY_LEN];
        memcpy(z, priv, sizeof(z));
        z[31] = (z[31] & 127) | 64;
        z[0] &= 248;

        memset(global->t, 0, sizeof(global->t));
        memcpy(b, BASE, sizeof(gf_t));
        a[0] = 1;
        d[0] = 1;

        for (int i = 254; i >= 0; i--) {
                int r = (z[i >> 3] >> (i & 7)) & 1;
                gf_swap(a, b, r);
                gf_swap(c, d, r);
                gf_add(e, a, c, 1);
                gf_add(a, a, c, -1);
                gf_add(c, b, d, 1);
                gf_add(b, b, d, -1);
                gf_mul(d, e, e);
                gf_mul(f, a, a);
                gf_mul(a, c, a);
                gf_mul(c, b, e);
                gf_add(e, a, c, 1);
                gf_add(a, a, c, -1);
                gf_mul(b, a, a);
                gf_add(c, d, f, -1);
                gf_mul(a, c, A24);
                gf_add(a, a, d, 1);
                gf_mul(c, c, a);
                gf_mul(a, d, f);
                gf_mul(d, b, BASE);
                gf_mul(b, e, e);
                gf_swap(a, b, r);
                gf_swap(c, d, r);
        }

        // inversion: c^(p - 2)
        memcpy(e, c, sizeof(gf_t));
        for (int i = 253; i >= 0; i--) {
                gf_mul(e, e, e);
                if ((i != 2) and (i != 4)) {
                        gf_mul(e, e, c);
                }
        }

        gf_mul(a, a, e);
        gf_pack(pub, a);

        memset(global->t, 0, sizeof(global->t));
        memset(z, 0, sizeof(z));
}

//==============================================================================
/**
 * @brief  Convert key to base64.
 *
 * @param  key          key
 * @param  str          string
 */
//==============================================================================
static void key_to_string(const u8_t key[KEY_LEN], char str[KEY_STR_LEN])
{
        static const char *const DIGITS = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

        u32_t acc = 0;
        size_t bits = 0;
        size_t n = 0;

        for (size_t i = 0; i < KEY_LEN; i++) {
                acc = (acc << 8) | key[i];
                bits += 8;
                while (bits >= 6) {
                        bits -= 6;
                        str[n++] = DIGITS[(acc >> bits) & 63];
                }
        }

        str[n++] = DIGITS[(acc << 2) & 63];
        str[n++] = '=';
        str[n] = '\0';
}

//==============================================================================
/**
 * @brief  Convert base64 string to key.
 *
 * @param  str          string (white characters at the end are ignored)
 * @param  key          key
 *
 * @return True on success.
 */
//==============================================================================
static bool string_to_key(const char *str, u8_t key[KEY_LEN])
{
        u32_t acc = 0;
        size_t bits = 0;
        size_t n = 0;

        if (strcspn(str, " \t\r\n") != KEY_STR_LEN - 1) {
                return false;
        }

        for (size_t i = 0; i < KEY_STR_LEN - 2; i++) {
                char c = str[i];
                u32_t v;

                if ((c >= 'A') and (c <= 'Z')) {
                        v = c - 'A';
                } else if ((c >= 'a') and (c <= 'z')) {
                        v = c - 'a' + 26;
                } else if ((c >= '0') and (c <= '9')) {
                        v = c - '0' + 52;
                } else if (c == '+') {
                        v = 62;
                } else if (c == '/') {
                        v = 63;
                } else {
                        return false;
                }

                acc = (acc << 6) | v;
                bits += 6;
                if (bits >= 8) {
                        bits -= 8;
                        key[n++] = (acc >> bits) & 0xFF;
                }
        }

        return (str[KEY_STR_LEN - 2] == '=') and ((acc & 3) == 0);
}

//==============================================================================
/**
 * @brief  Create private or preshared key.
 *
 * @param  is_private   private key (bits required by X25519 are set)
 *
 * @return Program status.
 */
//==============================================================================
static int generate_key(bool is_private)
{
        u8_t key[KEY_LEN];
        char str[KEY_STR_LEN];

        if (getentropy(key, sizeof(key)) != 0) {
                perror("/dev/urandom");
                return EXIT_FAILURE;
        }

        if (is_private) {
                key[0] &= 248;
                key[31] = (key[31] & 127) | 64;
        }

        struct stat st;
        if ((fstat(fileno(stdout), &st) == 0) and S_ISREG(st.st_mode) and (st.st_mode & 077)) {
                fputs("Warning: key is saved in file accessible by other users (chmod 600)\n", stderr);
        }

        key_to_string(key, str);
        puts(str);

        memset(key, 0, sizeof(key));
        memset(str, 0, sizeof(str));

        return EXIT_SUCCESS;
}

//==============================================================================
/**
 * @brief  Read private key from stdin and print public key.
 *
 * @return Program status.
 */
//==============================================================================
static int print_public_key(void)
{
        u8_t key[KEY_LEN];
        char str[64];

        if (not fgets(str, sizeof(str), stdin) or not string_to_key(str, key)) {
                fputs("Incorrect key\n", stderr);
                return EXIT_FAILURE;
        }

        u8_t pub[KEY_LEN];
        calculate_public_key(pub, key);

        key_to_string(pub, str);
        puts(str);

        memset(key, 0, sizeof(key));

        return EXIT_SUCCESS;
}

//==============================================================================
/**
 * @brief  Print amount of data.
 *
 * @param  bytes        number of bytes
 */
//==============================================================================
static void print_bytes(u32_t bytes)
{
        if (bytes >= 1024 * 1024) {
                printf("%lu.%lu MiB", bytes >> 20, ((bytes & 0xFFFFF) * 10) >> 20);
        } else if (bytes >= 1024) {
                printf("%lu.%lu KiB", bytes >> 10, ((bytes & 0x3FF) * 10) >> 10);
        } else {
                printf("%lu B", bytes);
        }
}

//==============================================================================
/**
 * @brief  Print status of network.
 *
 * @param  netname      network name
 * @param  quiet        do not print message if network is not WireGuard
 *
 * @return Program status.
 */
//==============================================================================
static int show_network(const char *netname, bool quiet)
{
        size_t size = sizeof(NET_INET_wg_status_t) + (MAX_PEERS * sizeof(NET_INET_wg_peer_status_t));
        NET_INET_wg_status_t *status = calloc(1, size);
        if (not status) {
                perror(netname);
                return EXIT_FAILURE;
        }

        // port is always set for configured WireGuard, other networks do not write it
        NET_family_t family;
        int err = ifstatus(netname, &family, status, size);
        if ((err != 0) or (family != NET_FAMILY__INET) or (status->listen_port == 0)) {
                if (not quiet) {
                        fprintf(stderr, "%s: %s\n", netname,
                                err ? strerror(errno) : "is not configured WireGuard network");
                }
                free(status);
                return EXIT_FAILURE;
        }

        char str[KEY_STR_LEN];
        key_to_string(status->public_key, str);
        printf("interface: %s\n", netname);
        printf("  public key: %s\n", str);
        printf("  listening port: %u\n", status->listen_port);

        for (size_t i = 0; i < min(status->peers_count, MAX_PEERS); i++) {
                const NET_INET_wg_peer_status_t *peer = &status->peers[i];

                key_to_string(peer->public_key, str);
                printf("\npeer: %s\n", str);

                if (peer->endpoint.port) {
                        printf("  endpoint: %u.%u.%u.%u:%u\n",
                                cast(uint, NET_INET_IPv4_a(peer->endpoint.addr)),
                                cast(uint, NET_INET_IPv4_b(peer->endpoint.addr)),
                                cast(uint, NET_INET_IPv4_c(peer->endpoint.addr)),
                                cast(uint, NET_INET_IPv4_d(peer->endpoint.addr)), peer->endpoint.port);
                }

                printf("  allowed ips: %u.%u.%u.%u/%d\n", cast(uint, NET_INET_IPv4_a(peer->address)),
                        cast(uint, NET_INET_IPv4_b(peer->address)),
                        cast(uint, NET_INET_IPv4_c(peer->address)),
                        cast(uint, NET_INET_IPv4_d(peer->address)), __builtin_popcount(peer->mask));

                if (peer->handshake_age != NET_INET_WG_NO_HANDSHAKE) {
                        printf("  latest handshake: %lu s ago\n", peer->handshake_age);
                        printf("  transfer: ");
                        print_bytes(peer->rx_bytes);
                        printf(" received, ");
                        print_bytes(peer->tx_bytes);
                        printf(" sent\n");
                }
        }

        free(status);
        return EXIT_SUCCESS;
}

//==============================================================================
/**
 * @brief  Print status of all WireGuard networks.
 *
 * @return Program status.
 */
//==============================================================================
static int show_all(void)
{
        int n = iflist(global->network, ARRAY_SIZE(global->network));

        for (int i = 0; i < n; i++) {
                show_network(global->network[i], true);
        }

        return EXIT_SUCCESS;
}

//==============================================================================
/**
 * @brief  Program main function.
 *
 * @param  argc         count of arguments
 * @param  argv         arguments
 *
 * @return Program status.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        const char *cmd = (argc > 1) ? argv[1] : "show";

        if (isstreq(cmd, "genkey")) {
                return generate_key(true);
        }

        if (isstreq(cmd, "genpsk")) {
                return generate_key(false);
        }

        if (isstreq(cmd, "pubkey")) {
                return print_public_key();
        }

        if (isstreq(cmd, "show")) {
                return (argc > 2) ? show_network(argv[2], false) : show_all();
        }

        printf("Usage: %s [command]\n", argv[0]);
        puts("  show [<network>]  status of WireGuard networks (default)");
        puts("  genkey            create private key");
        puts("  genpsk            create preshared key");
        puts("  pubkey            read private key from stdin and print public key");

        return (isstreq(cmd, "-h") or isstreq(cmd, "--help")) ? EXIT_SUCCESS : EXIT_FAILURE;
}

/*==============================================================================
  End of file
==============================================================================*/
