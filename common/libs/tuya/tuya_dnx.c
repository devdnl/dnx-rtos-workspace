/*==============================================================================
File    tuya_dnx.c

Author  Daniel Zorychta

Brief   dnx RTOS glue of the tuya library: /dev/crypto, /dev/urandom and INET
        sockets.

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
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dnx/misc.h>
#include <crypto/cryptodev.h>
#include <dnx/net.h>
#include "tuya_dnx.h"

/*==============================================================================
  Local function definitions
==============================================================================*/
//==============================================================================
/**
 * @brief  Creates a /dev/crypto session.
 *
 * @return Session identifier or 0 on error.
 */
//==============================================================================
static uint32_t session_open(int fd, uint32_t cipher, uint32_t mac, const uint8_t *key, size_t key_len)
{
        struct session_op sess = {
                .cipher = cipher,
                .key = cipher ? cast(uint8_t *, key) : NULL,
                .keylen = cipher ? cast(uint32_t, key_len) : 0,
                .mac = mac,
                .mackey = mac ? cast(uint8_t *, key) : NULL,
                .mackeylen = mac ? cast(uint32_t, key_len) : 0,
        };

        return (ioctl(fd, CIOCGSESSION, &sess) == 0) ? sess.ses : 0;
}

//==============================================================================
/**
 * @brief  Releases a /dev/crypto session.
 */
//==============================================================================
static void session_close(int fd, uint32_t ses)
{
        ioctl(fd, CIOCFSESSION, &ses);
}

//==============================================================================
/**
 * @brief  AES-128-ECB (without padding) by /dev/crypto.
 */
//==============================================================================
static int crypto_aes128_ecb(void *ctx, const uint8_t *key, const uint8_t *in, uint8_t *out, size_t len,
        bool encrypt)
{
        tuya_dnx_t *d = ctx;

        uint32_t ses = session_open(d->crypto_fd, CRYPTO_AES_ECB, 0, key, TUYA_KEY_SIZE);
        if (ses == 0) {
                return -1;
        }

        struct crypt_op cop = {
                .ses = ses,
                .op = encrypt ? COP_ENCRYPT : COP_DECRYPT,
                .flags = 0,
                .len = cast(uint32_t, len),
                .src = cast(uint8_t *, in),
                .dst = out,
                .iv = NULL,
        };

        int err = ioctl(d->crypto_fd, CIOCCRYPT, &cop);

        session_close(d->crypto_fd, ses);

        return (err == 0) ? 0 : -1;
}

//==============================================================================
/**
 * @brief  HMAC-SHA256 by /dev/crypto.
 */
//==============================================================================
static int crypto_hmac_sha256(void *ctx, const uint8_t *key, size_t key_len, const uint8_t *data, size_t len,
        uint8_t *out)
{
        tuya_dnx_t *d = ctx;

        uint32_t ses = session_open(d->crypto_fd, 0, CRYPTO_SHA2_256_HMAC, key, key_len);
        if (ses == 0) {
                return -1;
        }

        struct crypt_op cop = {
                .ses = ses,
                .flags = 0,
                .len = cast(uint32_t, len),
                .src = cast(uint8_t *, data),
                .mac = out,
        };

        int err = ioctl(d->crypto_fd, CIOCCRYPT, &cop);

        session_close(d->crypto_fd, ses);

        return (err == 0) ? 0 : -1;
}

//==============================================================================
/**
 * @brief  Random bytes from /dev/urandom.
 */
//==============================================================================
static int crypto_random(void *ctx, uint8_t *buf, size_t len)
{
        tuya_dnx_t *d = ctx;

        while (len > 0) {
                ssize_t n = read(d->random_fd, buf, len);
                if (n <= 0) {
                        return -1;
                }

                buf += n;
                len -= cast(size_t, n);
        }

        return 0;
}

//==============================================================================
/**
 * @brief  Writes to the socket.
 */
//==============================================================================
static int io_write(void *ctx, const void *buf, size_t len)
{
        tuya_dnx_t *d = ctx;
        return socket_write(d->sock, buf, len);
}

//==============================================================================
/**
 * @brief  Reads from the socket.
 */
//==============================================================================
static int io_read(void *ctx, void *buf, size_t len)
{
        tuya_dnx_t *d = ctx;
        return socket_read(d->sock, buf, len);
}

//==============================================================================
/**
 * @brief  Parses an IPv4 address.
 */
//==============================================================================
static bool parse_ip(const char *s, NET_INET_sockaddr_t *addr)
{
        unsigned a, b, c, e;
        char end;

        if ((sscanf(s, "%u.%u.%u.%u%c", &a, &b, &c, &e, &end) == 4) and (a < 256) and (b < 256) and
                (c < 256) and (e < 256)) {
                addr->addr = NET_INET_IPv4(a, b, c, e);
                return true;
        }

        return false;
}

/*==============================================================================
  Exported function definitions
==============================================================================*/
//==============================================================================
/**
 * @brief  Connect to the device and start the session.
 */
//==============================================================================
int tuya_dnx_open(tuya_dnx_t *d, tuya_t *t, const char *netname, const char *ip, const char *dev_id,
        const char *local_key, int version, unsigned timeout_ms)
{
        if ((d == NULL) or (t == NULL) or (netname == NULL) or (ip == NULL)) {
                return TUYA_ERR_ARG;
        }

        NET_INET_sockaddr_t addr = {.addr = NET_INET_IPv4_ANY, .port = TUYA_PORT};

        d->crypto_fd = -1;
        d->random_fd = -1;
        d->sock = NULL;

        if (not parse_ip(ip, &addr)) {
                return TUYA_ERR_ARG;
        }

        d->crypto_fd = open("/dev/crypto", O_RDWR);
        if (d->crypto_fd < 0) {
                return TUYA_ERR_IO;
        }

        d->random_fd = open("/dev/urandom", O_RDONLY);
        if (d->random_fd < 0) {
                return TUYA_ERR_IO;
        }

        d->sock = socket_open(netname, NET_SOCKET_TYPE__STREAM, 0);
        if (d->sock == NULL) {
                return TUYA_ERR_IO;
        }

        socket_set_recv_timeout(d->sock, timeout_ms);
        socket_set_send_timeout(d->sock, timeout_ms);

        if (socket_connect(d->sock, &addr, sizeof(addr)) != 0) {
                return TUYA_ERR_IO;
        }

        const tuya_io_t io = {
                .write = io_write,
                .read = io_read,
                .ctx = d,
        };

        const tuya_crypto_t crypto = {
                .aes128_ecb = crypto_aes128_ecb,
                .hmac_sha256 = crypto_hmac_sha256,
                .random = crypto_random,
                .ctx = d,
        };

        int err = tuya_init(t, &io, &crypto, dev_id, local_key, version);
        if (err != TUYA_OK) {
                return err;
        }

        return tuya_open(t);
}

//==============================================================================
/**
 * @brief  Close the connection and release the resources.
 */
//==============================================================================
void tuya_dnx_close(tuya_dnx_t *d)
{
        if (d == NULL) {
                return;
        }

        if (d->sock) {
                socket_close(d->sock);
                d->sock = NULL;
        }

        if (d->random_fd >= 0) {
                close(d->random_fd);
                d->random_fd = -1;
        }

        if (d->crypto_fd >= 0) {
                close(d->crypto_fd);
                d->crypto_fd = -1;
        }
}

/*==============================================================================
  End of file
==============================================================================*/
