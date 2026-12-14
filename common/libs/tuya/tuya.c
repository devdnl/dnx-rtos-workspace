/*==============================================================================
File    tuya.c

Author  Daniel Zorychta

Brief   Tuya local (LAN) protocol client, versions 3.3 and 3.4.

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
#include <time.h>
#include <dnx/misc.h>
#include "tuya.h"

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define PREFIX              0x000055AAUL
#define SUFFIX              0x0000AA55UL
#define HEADER_SIZE         16U /* prefix, seqno, command, length */
#define RETCODE_SIZE        4U
#define VERSION_HEADER_SIZE 15U /* "3.x" and 12 zeros */
#define TAIL_SIZE_33        8U  /* CRC32 and suffix */
#define TAIL_SIZE_34        36U /* HMAC-SHA256 and suffix */
#define HMAC_SIZE           32U
#define NONCE_SIZE          16U
#define MAX_SKIPPED_FRAMES  6

#define CMD_SESS_KEY_START  0x03U
#define CMD_SESS_KEY_RESP   0x04U
#define CMD_SESS_KEY_FINISH 0x05U
#define CMD_CONTROL         0x07U
#define CMD_STATUS          0x08U
#define CMD_HEART_BEAT      0x09U
#define CMD_DP_QUERY        0x0AU
#define CMD_CONTROL_NEW     0x0DU
#define CMD_DP_QUERY_NEW    0x10U

/*==============================================================================
  Local function definitions
==============================================================================*/
//==============================================================================
/**
 * @brief  Writes a 32-bit big-endian value.
 */
//==============================================================================
static void put_be32(uint8_t *p, uint32_t v)
{
        p[0] = cast(uint8_t, v >> 24);
        p[1] = cast(uint8_t, v >> 16);
        p[2] = cast(uint8_t, v >> 8);
        p[3] = cast(uint8_t, v);
}

//==============================================================================
/**
 * @brief  Reads a 32-bit big-endian value.
 */
//==============================================================================
static uint32_t get_be32(const uint8_t *p)
{
        return (cast(uint32_t, p[0]) << 24) | (cast(uint32_t, p[1]) << 16) | (cast(uint32_t, p[2]) << 8) |
                cast(uint32_t, p[3]);
}

//==============================================================================
/**
 * @brief  CRC32 (IEEE 802.3, the same as zlib).
 */
//==============================================================================
static uint32_t crc32(const uint8_t *data, size_t len)
{
        uint32_t crc = 0xFFFFFFFFUL;

        while (len--) {
                crc ^= *data++;

                for (int i = 0; i < 8; i++) {
                        crc = (crc & 1U) ? ((crc >> 1) ^ 0xEDB88320UL) : (crc >> 1);
                }
        }

        return ~crc;
}

//==============================================================================
/**
 * @brief  Appends PKCS#7 padding (block size 16).
 *
 * @return Length of the padded data (the buffer must have room for 16 more bytes).
 */
//==============================================================================
static size_t pad16(uint8_t *p, size_t len)
{
        size_t pad = 16U - (len % 16U);
        memset(&p[len], cast(int, pad), pad);
        return len + pad;
}

//==============================================================================
/**
 * @brief  Removes PKCS#7 padding.
 *
 * @return Length without padding or -1 if the padding is invalid.
 */
//==============================================================================
static int unpad16(const uint8_t *p, size_t len)
{
        if (len == 0) {
                return -1;
        }

        size_t pad = p[len - 1];
        if ((pad < 1U) or (pad > 16U) or (pad > len)) {
                return -1;
        }

        return cast(int, len - pad);
}

//==============================================================================
/**
 * @brief  Writes the version header ("3.x" + 12 zeros).
 */
//==============================================================================
static void put_version_header(const tuya_t *t, uint8_t *p)
{
        memset(p, 0, VERSION_HEADER_SIZE);
        p[0] = '3';
        p[1] = '.';
        p[2] = (t->version == TUYA_VERSION_34) ? '4' : '3';
}

//==============================================================================
/**
 * @brief  Checks if the data start with the version header.
 */
//==============================================================================
static bool has_version_header(const tuya_t *t, const uint8_t *p, size_t len)
{
        return (len >= VERSION_HEADER_SIZE) and (p[0] == '3') and (p[1] == '.') and
                (p[2] == cast(uint8_t, (t->version == TUYA_VERSION_34) ? '4' : '3'));
}

//==============================================================================
/**
 * @brief  Writes all data to the transport.
 */
//==============================================================================
static int write_all(tuya_t *t, const uint8_t *p, size_t len)
{
        while (len > 0) {
                int n = t->io.write(t->io.ctx, p, len);
                if (n <= 0) {
                        return TUYA_ERR_IO;
                }

                p += n;
                len -= cast(size_t, n);
        }

        return TUYA_OK;
}

//==============================================================================
/**
 * @brief  Reads exactly @p len bytes from the transport.
 */
//==============================================================================
static int read_exact(tuya_t *t, uint8_t *p, size_t len)
{
        while (len > 0) {
                int n = t->io.read(t->io.ctx, p, len);
                if (n <= 0) {
                        return TUYA_ERR_IO;
                }

                p += n;
                len -= cast(size_t, n);
        }

        return TUYA_OK;
}

//==============================================================================
/**
 * @brief  Builds and sends a frame.
 *
 * Protocol 3.3: the payload is encrypted, the version header (if any) is
 * placed before the encrypted data. Protocol 3.4: the version header (if any)
 * is encrypted together with the payload.
 *
 * @param  t            context
 * @param  cmd          command
 * @param  ver_hdr      add the version header
 * @param  plain        payload
 * @param  plen         payload length
 * @param  key          AES and HMAC key
 */
//==============================================================================
static int send_frame(tuya_t *t, uint32_t cmd, bool ver_hdr, const void *plain, size_t plen,
        const uint8_t *key)
{
        const bool v34 = (t->version == TUYA_VERSION_34);
        const size_t hlen = ver_hdr ? VERSION_HEADER_SIZE : 0U;
        const size_t tail = v34 ? TAIL_SIZE_34 : TAIL_SIZE_33;

        if ((HEADER_SIZE + hlen + plen + 16U + tail) > sizeof(t->buf)) {
                return TUYA_ERR_SIZE;
        }

        uint8_t *p = &t->buf[HEADER_SIZE];
        uint8_t *enc = p;
        size_t inner;

        if (ver_hdr) {
                put_version_header(t, p);
        }

        if (v34) {
                memcpy(&p[hlen], plain, plen);
                inner = hlen + plen;
        } else {
                enc = &p[hlen];
                memcpy(enc, plain, plen);
                inner = plen;
        }

        size_t padded = pad16(enc, inner);
        size_t payload_len = cast(size_t, enc - p) + padded;

        if (t->crypto.aes128_ecb(t->crypto.ctx, key, enc, enc, padded, true) != 0) {
                return TUYA_ERR_CRYPTO;
        }

        put_be32(&t->buf[0], PREFIX);
        put_be32(&t->buf[4], t->seqno++);
        put_be32(&t->buf[8], cmd);
        put_be32(&t->buf[12], cast(uint32_t, payload_len + tail));

        uint8_t *end = &t->buf[HEADER_SIZE + payload_len];

        if (v34) {
                if (t->crypto.hmac_sha256(t->crypto.ctx, key, TUYA_KEY_SIZE, t->buf,
                            HEADER_SIZE + payload_len, end) != 0) {
                        return TUYA_ERR_CRYPTO;
                }

                put_be32(&end[HMAC_SIZE], SUFFIX);
        } else {
                put_be32(&end[0], crc32(t->buf, HEADER_SIZE + payload_len));
                put_be32(&end[4], SUFFIX);
        }

        return write_all(t, t->buf, HEADER_SIZE + payload_len + tail);
}

//==============================================================================
/**
 * @brief  Receives and decodes a frame.
 *
 * The decrypted payload (without the result code and the version header) is
 * left in the context buffer.
 *
 * @param  t            context
 * @param  key          AES and HMAC key
 * @param  cmd          [out] command
 * @param  retcode      [out] result code of the device
 * @param  plain        [out] payload
 * @param  plen         [out] payload length
 */
//==============================================================================
static int recv_frame(tuya_t *t, const uint8_t *key, uint32_t *cmd, uint32_t *retcode, const uint8_t **plain,
        size_t *plen)
{
        const bool v34 = (t->version == TUYA_VERSION_34);
        const size_t tail = v34 ? TAIL_SIZE_34 : TAIL_SIZE_33;

        int err = read_exact(t, t->buf, HEADER_SIZE);
        if (err != TUYA_OK) {
                return err;
        }

        if (get_be32(&t->buf[0]) != PREFIX) {
                return TUYA_ERR_PROTO;
        }

        uint32_t length = get_be32(&t->buf[12]);
        if ((length < (RETCODE_SIZE + tail)) or (length > (sizeof(t->buf) - HEADER_SIZE))) {
                return TUYA_ERR_PROTO;
        }

        err = read_exact(t, &t->buf[HEADER_SIZE], length);
        if (err != TUYA_OK) {
                return err;
        }

        const size_t body = HEADER_SIZE + length - tail; /* header + retcode + payload */
        const uint8_t *end = &t->buf[body];

        if (v34) {
                uint8_t hmac[HMAC_SIZE];

                if (t->crypto.hmac_sha256(t->crypto.ctx, key, TUYA_KEY_SIZE, t->buf, body, hmac) != 0) {
                        return TUYA_ERR_CRYPTO;
                }

                if (memcmp(hmac, end, HMAC_SIZE) != 0) {
                        return TUYA_ERR_AUTH;
                }
        } else {
                if (crc32(t->buf, body) != get_be32(end)) {
                        return TUYA_ERR_AUTH;
                }
        }

        *cmd = get_be32(&t->buf[8]);
        *retcode = get_be32(&t->buf[HEADER_SIZE]);

        uint8_t *p = &t->buf[HEADER_SIZE + RETCODE_SIZE];
        size_t len = length - tail - RETCODE_SIZE;

        if ((not v34) and has_version_header(t, p, len)) {
                p += VERSION_HEADER_SIZE;
                len -= VERSION_HEADER_SIZE;
        }

        if (len > 0) {
                if ((len % 16U) != 0) {
                        return TUYA_ERR_PROTO;
                }

                if (t->crypto.aes128_ecb(t->crypto.ctx, key, p, p, len, false) != 0) {
                        return TUYA_ERR_CRYPTO;
                }

                int n = unpad16(p, len);
                if (n < 0) {
                        return TUYA_ERR_AUTH;
                }

                len = cast(size_t, n);

                if (v34 and has_version_header(t, p, len)) {
                        p += VERSION_HEADER_SIZE;
                        len -= VERSION_HEADER_SIZE;
                }
        }

        *plain = p;
        *plen = len;

        return TUYA_OK;
}

//==============================================================================
/**
 * @brief  Session key negotiation of the protocol 3.4.
 */
//==============================================================================
static int negotiate_session_key(tuya_t *t)
{
        uint8_t local_nonce[NONCE_SIZE];
        uint8_t hmac[HMAC_SIZE];
        uint8_t mix[NONCE_SIZE];

        if (t->crypto.random(t->crypto.ctx, local_nonce, sizeof(local_nonce)) != 0) {
                return TUYA_ERR_CRYPTO;
        }

        int err = send_frame(t, CMD_SESS_KEY_START, false, local_nonce, sizeof(local_nonce), t->local_key);
        if (err != TUYA_OK) {
                return err;
        }

        uint32_t cmd, retcode;
        const uint8_t *plain;
        size_t plen;

        err = recv_frame(t, t->local_key, &cmd, &retcode, &plain, &plen);
        if (err != TUYA_OK) {
                /* the device closes the connection when it cannot verify the frame (wrong key) */
                return (err == TUYA_ERR_IO) ? TUYA_ERR_REFUSED : err;
        }

        if ((cmd != CMD_SESS_KEY_RESP) or (plen < (NONCE_SIZE + HMAC_SIZE))) {
                return TUYA_ERR_PROTO;
        }

        const uint8_t *remote_nonce = plain;

        if (t->crypto.hmac_sha256(t->crypto.ctx, t->local_key, TUYA_KEY_SIZE, local_nonce,
                    sizeof(local_nonce), hmac) != 0) {
                return TUYA_ERR_CRYPTO;
        }

        if (memcmp(hmac, &plain[NONCE_SIZE], HMAC_SIZE) != 0) {
                return TUYA_ERR_AUTH;
        }

        for (size_t i = 0; i < NONCE_SIZE; i++) {
                mix[i] = local_nonce[i] ^ remote_nonce[i];
        }

        if (t->crypto.hmac_sha256(t->crypto.ctx, t->local_key, TUYA_KEY_SIZE, remote_nonce, NONCE_SIZE,
                    hmac) != 0) {
                return TUYA_ERR_CRYPTO;
        }

        err = send_frame(t, CMD_SESS_KEY_FINISH, false, hmac, sizeof(hmac), t->local_key);
        if (err != TUYA_OK) {
                return err;
        }

        /* session key = AES-ECB(local key, local nonce xor remote nonce), no padding */
        if (t->crypto.aes128_ecb(t->crypto.ctx, t->local_key, mix, t->session_key, sizeof(mix), true) != 0) {
                return TUYA_ERR_CRYPTO;
        }

        return TUYA_OK;
}

//==============================================================================
/**
 * @brief  Returns the current key.
 */
//==============================================================================
static const uint8_t *current_key(const tuya_t *t)
{
        return t->session ? t->session_key : t->local_key;
}

//==============================================================================
/**
 * @brief  Current time for the "t" field.
 */
//==============================================================================
static unsigned long now(void)
{
        return cast(unsigned long, time(NULL));
}

/*==============================================================================
  Exported function definitions
==============================================================================*/
//==============================================================================
/**
 * @brief  Initialize the context.
 */
//==============================================================================
int tuya_init(tuya_t *t, const tuya_io_t *io, const tuya_crypto_t *crypto, const char *dev_id,
        const char *local_key, int version)
{
        if ((t == NULL) or (io == NULL) or (crypto == NULL) or (dev_id == NULL) or (local_key == NULL)) {
                return TUYA_ERR_ARG;
        }

        if ((version != TUYA_VERSION_33) and (version != TUYA_VERSION_34)) {
                return TUYA_ERR_ARG;
        }

        if ((io->read == NULL) or (io->write == NULL) or (crypto->aes128_ecb == NULL)) {
                return TUYA_ERR_ARG;
        }

        if ((version == TUYA_VERSION_34) and ((crypto->hmac_sha256 == NULL) or (crypto->random == NULL))) {
                return TUYA_ERR_ARG;
        }

        if ((strlen(local_key) != TUYA_KEY_SIZE) or (strlen(dev_id) > TUYA_DEVID_MAX) or
                (dev_id[0] == '\0')) {
                return TUYA_ERR_ARG;
        }

        memset(t, 0, sizeof(*t));
        t->io = *io;
        t->crypto = *crypto;
        t->version = cast(uint8_t, version);
        t->seqno = 1;

        memcpy(t->local_key, local_key, TUYA_KEY_SIZE);
        strcpy(t->dev_id, dev_id);

        return TUYA_OK;
}

//==============================================================================
/**
 * @brief  Start the session.
 */
//==============================================================================
int tuya_open(tuya_t *t)
{
        if (t == NULL) {
                return TUYA_ERR_ARG;
        }

        t->session = false;

        if (t->version == TUYA_VERSION_33) {
                return TUYA_OK;
        }

        int err = negotiate_session_key(t);
        if (err == TUYA_OK) {
                t->session = true;
        }

        return err;
}

//==============================================================================
/**
 * @brief  Set a boolean data point.
 */
//==============================================================================
int tuya_set_bool(tuya_t *t, unsigned dp, bool value)
{
        if (t == NULL) {
                return TUYA_ERR_ARG;
        }

        const bool v34 = (t->version == TUYA_VERSION_34);
        const uint32_t cmd = v34 ? CMD_CONTROL_NEW : CMD_CONTROL;
        int n;

        if (v34) {
                n = snprintf(t->json, sizeof(t->json),
                        "{\"protocol\":5,\"t\":%lu,\"data\":{\"dps\":{\"%u\":%s}}}", now(), dp,
                        value ? "true" : "false");
        } else {
                n = snprintf(t->json, sizeof(t->json),
                        "{\"devId\":\"%s\",\"uid\":\"%s\",\"t\":\"%lu\",\"dps\":{\"%u\":%s}}", t->dev_id,
                        t->dev_id, now(), dp, value ? "true" : "false");
        }

        if ((n <= 0) or (cast(size_t, n) >= sizeof(t->json))) {
                return TUYA_ERR_SIZE;
        }

        int err = send_frame(t, cmd, true, t->json, cast(size_t, n), current_key(t));
        if (err != TUYA_OK) {
                return err;
        }

        for (int i = 0; i < MAX_SKIPPED_FRAMES; i++) {
                uint32_t rcmd, retcode;
                const uint8_t *plain;
                size_t plen;

                err = recv_frame(t, current_key(t), &rcmd, &retcode, &plain, &plen);
                if (err != TUYA_OK) {
                        return err;
                }

                if ((rcmd == CMD_CONTROL) or (rcmd == CMD_CONTROL_NEW)) {
                        return (retcode == 0) ? TUYA_OK : TUYA_ERR_DEVICE;
                }

                /* some devices confirm the change by a status report only */
                if ((rcmd == CMD_STATUS) and (plen < sizeof(t->json))) {
                        bool reported;

                        memcpy(t->json, plain, plen);
                        t->json[plen] = '\0';

                        if (tuya_json_get_bool(t->json, dp, &reported) and (reported == value)) {
                                return TUYA_OK;
                        }
                }

                /* other frames (heart beat, other data points) are skipped */
        }

        return TUYA_ERR_PROTO;
}

//==============================================================================
/**
 * @brief  Read the status of all data points.
 */
//==============================================================================
int tuya_get_status(tuya_t *t, char *json, size_t size)
{
        if ((t == NULL) or (json == NULL) or (size == 0)) {
                return TUYA_ERR_ARG;
        }

        const bool v34 = (t->version == TUYA_VERSION_34);
        const uint32_t cmd = v34 ? CMD_DP_QUERY_NEW : CMD_DP_QUERY;
        int n;

        if (v34) {
                n = snprintf(t->json, sizeof(t->json), "{}");
        } else {
                n = snprintf(t->json, sizeof(t->json),
                        "{\"gwId\":\"%s\",\"devId\":\"%s\",\"uid\":\"%s\",\"t\":\"%lu\"}", t->dev_id,
                        t->dev_id, t->dev_id, now());
        }

        if ((n <= 0) or (cast(size_t, n) >= sizeof(t->json))) {
                return TUYA_ERR_SIZE;
        }

        int err = send_frame(t, cmd, false, t->json, cast(size_t, n), current_key(t));
        if (err != TUYA_OK) {
                return err;
        }

        for (int i = 0; i < MAX_SKIPPED_FRAMES; i++) {
                uint32_t rcmd, retcode;
                const uint8_t *plain;
                size_t plen;

                err = recv_frame(t, current_key(t), &rcmd, &retcode, &plain, &plen);
                if (err != TUYA_OK) {
                        return err;
                }

                if (rcmd != cmd) {
                        continue; /* skip status reports and heart beat */
                }

                if (retcode != 0) {
                        return TUYA_ERR_DEVICE;
                }

                if (plen == 0) {
                        continue; /* empty answer, wait for the data */
                }

                if (plen >= size) {
                        return TUYA_ERR_SIZE;
                }

                memcpy(json, plain, plen);
                json[plen] = '\0';

                return TUYA_OK;
        }

        return TUYA_ERR_PROTO;
}

//==============================================================================
/**
 * @brief  Find a boolean data point in the status JSON.
 */
//==============================================================================
bool tuya_json_get_bool(const char *json, unsigned dp, bool *value)
{
        if ((json == NULL) or (value == NULL)) {
                return false;
        }

        char key[16];
        int n = snprintf(key, sizeof(key), "\"%u\":", dp);
        if ((n <= 0) or (cast(size_t, n) >= sizeof(key))) {
                return false;
        }

        const char *dps = strstr(json, "\"dps\"");
        const char *p = strstr(dps ? dps : json, key);
        if (p == NULL) {
                return false;
        }

        p += n;
        while ((*p == ' ') or (*p == '\t')) {
                p++;
        }

        if (strncmp(p, "true", 4) == 0) {
                *value = true;
                return true;
        } else if (strncmp(p, "false", 5) == 0) {
                *value = false;
                return true;
        } else {
                return false;
        }
}

/*==============================================================================
  End of file
==============================================================================*/
