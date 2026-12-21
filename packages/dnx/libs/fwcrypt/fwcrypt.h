/*==============================================================================
File    fwcrypt.h

Author  Daniel Zorychta

Brief   Encrypted and signed firmware files: verification and decryption by
        /dev/crypto (CRYPTO driver). Files are created by tools/fwcrypt.py,
        documentation: tools/fwcrypt.md.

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

/*
 * File format (version 1, numbers little endian):
 *
 * | Offset    | Size | Field                                                   |
 * |-----------|------|---------------------------------------------------------|
 * | 0         | 8    | magic "DNXFWENC"                                        |
 * | 8         | 2    | format version (1)                                      |
 * | 10        | 2    | header size (64)                                        |
 * | 12        | 1    | cipher (1: AES-256-CTR, 128-bit big endian counter)     |
 * | 13        | 1    | signature (1: Ed25519 of SHA-256 of header and payload) |
 * | 14        | 2    | reserved (0)                                            |
 * | 16        | 8    | payload size N (plain text = cipher text)               |
 * | 24        | 4    | firmware version (user value)                           |
 * | 28        | 4    | flags (user value)                                      |
 * | 32        | 16   | initial counter block (random)                          |
 * | 48        | 8    | AES key ID: SHA-256(AES key)[0..7]                      |
 * | 56        | 8    | signing key ID: SHA-256(Ed25519 public key)[0..7]       |
 * | 64        | N    | payload encrypted by AES-256-CTR                        |
 * | 64 + N    | 64   | Ed25519 signature of SHA-256(bytes 0 .. 64 + N - 1)     |
 *
 * Encrypt-then-sign: signature covers header and cipher text, so file is
 * verified without the AES key. Data after the signature are ignored (image
 * can be stored on a raw partition).
 *
 * Decryption verifies the signature first (pass 1), then decrypts (pass 2).
 * Pass 2 computes the hash again: when the file was changed between passes,
 * the function returns EACCES at the end, so output written by the callback
 * must be used only when the function returned 0.
 *
 * Function returns 0 or errno value:
 *  - EINVAL - not a file of this format, unsupported version or algorithm,
 *  - EACCES - signature not valid, other signing key, file changed between
 *             passes,
 *  - EPERM  - other AES key (key ID of the file does not match),
 *  - ENOMEM, EIO, ENOENT, ... - errors of memory, file or /dev/crypto,
 *  - value returned by output callback.
 *
 * The thread calling the functions needs about 2 KiB of stack and 2.5 KiB of
 * heap for Ed25519 (software, once per file, independent of file size) and
 * 4 KiB of heap for buffers. Hash and decryption use the hardware of the CPU
 * through /dev/crypto when present.
 */

#ifndef _FWCRYPT_H_
#define _FWCRYPT_H_

/*==============================================================================
  Include files
==============================================================================*/
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*==============================================================================
  Exported macros
==============================================================================*/
#define FWCRYPT_MAGIC           "DNXFWENC"
#define FWCRYPT_FORMAT_VERSION  1
#define FWCRYPT_HEADER_SIZE     64
#define FWCRYPT_SIGNATURE_SIZE  64
#define FWCRYPT_AES_KEY_SIZE    32
#define FWCRYPT_PUBLIC_KEY_SIZE 32
#define FWCRYPT_IV_SIZE         16
#define FWCRYPT_KEY_ID_SIZE     8

#define FWCRYPT_CIPHER_AES_256_CTR       1
#define FWCRYPT_SIGNATURE_ED25519_SHA256 1

/** Default path of the CRYPTO driver. */
#define FWCRYPT_CRYPTO_DEVICE "/dev/crypto"

/*==============================================================================
  Exported object types
==============================================================================*/
/** Context of library (keys, sessions of /dev/crypto). */
typedef struct fwcrypt fwcrypt_t;

/** Information of file (header). */
typedef struct {
        uint16_t format;                          /*!< Format version. */
        uint8_t cipher;                           /*!< FWCRYPT_CIPHER_*. */
        uint8_t signature;                        /*!< FWCRYPT_SIGNATURE_*. */
        uint64_t size;                            /*!< Payload size. */
        uint32_t fw_version;                      /*!< Firmware version (user value). */
        uint32_t flags;                           /*!< Flags (user value). */
        uint8_t iv[FWCRYPT_IV_SIZE];              /*!< Initial counter block. */
        uint8_t aes_key_id[FWCRYPT_KEY_ID_SIZE];  /*!< AES key ID. */
        uint8_t sign_key_id[FWCRYPT_KEY_ID_SIZE]; /*!< Signing key ID. */
} fwcrypt_info_t;

/**
 * Output of decrypted data (called in order, offset is position in payload).
 * Return 0 to continue, other value (errno) stops decryption and is returned.
 */
typedef int (*fwcrypt_output_t)(void *arg, uint64_t offset, const void *data, size_t len);

/*==============================================================================
  Exported objects
==============================================================================*/

/*==============================================================================
  Exported functions
==============================================================================*/
/**
 * @brief  Create context: open /dev/crypto and create sessions.
 *
 * @param  aes_key      AES-256 key (32 bytes), NULL: only verification
 * @param  pub_key      Ed25519 public key (32 bytes)
 *
 * @return Context or NULL on error (errno is set).
 */
extern fwcrypt_t *fwcrypt_new(const uint8_t *aes_key, const uint8_t *pub_key);

/**
 * @brief  Release context (keys are wiped).
 *
 * @param  ctx          context (NULL is allowed)
 */
extern void fwcrypt_delete(fwcrypt_t *ctx);

/**
 * @brief  Read header of file (no verification).
 *
 * @param  path         file or device
 * @param  info         information
 *
 * @return 0 or errno value.
 */
extern int fwcrypt_read_info(const char *path, fwcrypt_info_t *info);

/**
 * @brief  Verify signature of file.
 *
 * @param  ctx          context
 * @param  path         file or device
 * @param  info         information (can be NULL)
 *
 * @return 0 or errno value.
 */
extern int fwcrypt_verify(fwcrypt_t *ctx, const char *path, fwcrypt_info_t *info);

/**
 * @brief  Verify and decrypt file. Data are passed to output only when the
 *         signature is valid. Use output only when 0 is returned.
 *
 * @param  ctx          context (with AES key)
 * @param  path         file or device
 * @param  output       output of plain text
 * @param  arg          argument of output
 * @param  info         information (can be NULL)
 *
 * @return 0 or errno value.
 */
extern int fwcrypt_decrypt(fwcrypt_t *ctx, const char *path, fwcrypt_output_t output, void *arg,
        fwcrypt_info_t *info);

/**
 * @brief  Verify and decrypt file to other file. Output file is removed on
 *         error.
 *
 * @param  ctx          context (with AES key)
 * @param  path         file or device
 * @param  out_path     output file
 * @param  info         information (can be NULL)
 *
 * @return 0 or errno value.
 */
extern int fwcrypt_decrypt_to_file(fwcrypt_t *ctx, const char *path, const char *out_path,
        fwcrypt_info_t *info);

#ifdef __cplusplus
}
#endif

#endif /* _FWCRYPT_H_ */
/*==============================================================================
  End of file
==============================================================================*/
