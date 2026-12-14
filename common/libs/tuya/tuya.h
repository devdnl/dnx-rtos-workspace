/*==============================================================================
File    tuya.h

Author  Daniel Zorychta

Brief   Tuya local (LAN) protocol client, versions 3.3 and 3.4.

        The library does not use global variables, sockets or a crypto engine
        directly. The caller provides the transport (@ref tuya_io_t) and the
        crypto primitives (@ref tuya_crypto_t), so the same code runs on the
        target and on a PC.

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

/**
@defgroup _TUYA_H_ _TUYA_H_

Tuya LAN protocol client (TCP port 6668).

Typical use:

@code
tuya_t *t = malloc(sizeof(tuya_t));
tuya_init(t, &io, &crypto, "bf0123456789abcdefghij", "0123456789abcdef", TUYA_VERSION_34);
if (tuya_open(t) == TUYA_OK) {          // handshake (3.4)
        tuya_set_bool(t, 1, true);      // DP 1 on
}
@endcode
*/
/**@{*/

#pragma once

/*==============================================================================
  Include files
==============================================================================*/
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/*==============================================================================
  Exported macros
==============================================================================*/
#define TUYA_VERSION_33 33 /*!< Protocol 3.3: AES-128-ECB, CRC32. */
#define TUYA_VERSION_34 34 /*!< Protocol 3.4: session key, HMAC-SHA256. */

#define TUYA_PORT      6668 /*!< TCP port of the device. */
#define TUYA_KEY_SIZE  16   /*!< Size of the local key (ASCII, used as AES key). */
#define TUYA_DEVID_MAX 32   /*!< Maximum length of the device ID. */
#define TUYA_FRAME_MAX 768  /*!< Maximum size of a frame (sent and received). */
#define TUYA_JSON_MAX  384  /*!< Maximum size of a JSON payload. */

/*==============================================================================
  Exported object types
==============================================================================*/
/** Result codes (0 is success, errors are negative). */
enum {
        TUYA_OK = 0,           /*!< Success. */
        TUYA_ERR_ARG = -1,     /*!< Invalid argument. */
        TUYA_ERR_IO = -2,      /*!< Transport error, timeout or connection closed. */
        TUYA_ERR_PROTO = -3,   /*!< Malformed frame or unexpected command. */
        TUYA_ERR_AUTH = -4,    /*!< Checksum or handshake verification failed (wrong key?). */
        TUYA_ERR_CRYPTO = -5,  /*!< Crypto backend error. */
        TUYA_ERR_DEVICE = -6,  /*!< Device returned a non-zero result code. */
        TUYA_ERR_SIZE = -7,    /*!< Payload does not fit in the buffer. */
        TUYA_ERR_REFUSED = -8, /*!< No answer to the handshake (3.4): wrong local key or version? */
};

/** Transport (a connected TCP stream). */
typedef struct {
        /** Writes @p len bytes. Returns the number of written bytes (may be less than @p len), <= 0 on error.
         */
        int (*write)(void *ctx, const void *buf, size_t len);

        /** Reads up to @p len bytes. Returns the number of bytes (> 0), <= 0 on error, timeout or EOF. */
        int (*read)(void *ctx, void *buf, size_t len);

        void *ctx; /*!< Argument passed to the callbacks. */
} tuya_io_t;

/** Crypto primitives. All callbacks return 0 on success. */
typedef struct {
        /** AES-128-ECB without padding; @p len is a multiple of 16; @p in and @p out may be the same buffer.
         */
        int (*aes128_ecb)(void *ctx, const uint8_t *key, const uint8_t *in, uint8_t *out, size_t len,
                bool encrypt);

        /** HMAC-SHA256 (32 bytes of output). Needed for protocol 3.4 only. */
        int (*hmac_sha256)(void *ctx, const uint8_t *key, size_t key_len, const uint8_t *data, size_t len,
                uint8_t *out);

        /** Random bytes (session nonce). Needed for protocol 3.4 only. */
        int (*random)(void *ctx, uint8_t *buf, size_t len);

        void *ctx; /*!< Argument passed to the callbacks. */
} tuya_crypto_t;

/** Connection context. Initialize with tuya_init(); do not access the fields directly. */
typedef struct {
        tuya_io_t io;
        tuya_crypto_t crypto;
        uint8_t local_key[TUYA_KEY_SIZE];
        uint8_t session_key[TUYA_KEY_SIZE];
        uint32_t seqno;
        uint8_t version;
        bool session;
        char dev_id[TUYA_DEVID_MAX + 1];
        uint8_t buf[TUYA_FRAME_MAX];
        char json[TUYA_JSON_MAX];
} tuya_t;

/*==============================================================================
  Exported functions
==============================================================================*/
/**
 * @brief  Initialize the context.
 *
 * @param  t            context
 * @param  io           transport (already connected to the device, port TUYA_PORT)
 * @param  crypto       crypto backend
 * @param  dev_id       device ID (as in devices.json)
 * @param  local_key    local key, exactly @ref TUYA_KEY_SIZE characters
 * @param  version      @ref TUYA_VERSION_33 or @ref TUYA_VERSION_34
 *
 * @return TUYA_OK or TUYA_ERR_ARG.
 */
extern int tuya_init(tuya_t *t, const tuya_io_t *io, const tuya_crypto_t *crypto, const char *dev_id,
        const char *local_key, int version);

/**
 * @brief  Start the session (the session key negotiation for 3.4; no-op for 3.3).
 *
 * @param  t            context
 *
 * @return TUYA_OK or an error (TUYA_ERR_AUTH means a wrong local key).
 */
extern int tuya_open(tuya_t *t);

/**
 * @brief  Set a boolean data point (e.g. relay: DP 1).
 *
 * @param  t            context
 * @param  dp           data point ID
 * @param  value        new value
 *
 * @return TUYA_OK or an error.
 */
extern int tuya_set_bool(tuya_t *t, unsigned dp, bool value);

/**
 * @brief  Read the status of all data points.
 *
 * @param  t            context
 * @param  json         output buffer (e.g. {"dps":{"1":true}}), always terminated
 * @param  size         size of @p json
 *
 * @return TUYA_OK or an error.
 */
extern int tuya_get_status(tuya_t *t, char *json, size_t size);

/**
 * @brief  Find a boolean data point in the status JSON.
 *
 * @param  json         status JSON
 * @param  dp           data point ID
 * @param  value        result
 *
 * @return true if the data point was found.
 */
extern bool tuya_json_get_bool(const char *json, unsigned dp, bool *value);

#ifdef __cplusplus
}
#endif

/**@}*/
/*==============================================================================
  End of file
==============================================================================*/
