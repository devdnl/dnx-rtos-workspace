/*==============================================================================
File    fwcrypt.c

Author  Daniel Zorychta

Brief   Encrypted and signed firmware files: verification and decryption by
        /dev/crypto (CRYPTO driver). Files are created by tools/fwcrypt.py.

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
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <iso646.h>
#include <crypto/cryptodev.h>
#include "fwcrypt.h"
#include "ed25519.h"

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
/** Size of I/O buffers (multiple of AES block). */
#define CHUNK_SIZE 2048

#define SHA256_SIZE 32

/** Maximal payload size (file offsets are 32-bit). */
#define MAX_PAYLOAD_SIZE (0x7FFFFFFFUL - FWCRYPT_HEADER_SIZE - FWCRYPT_SIGNATURE_SIZE)

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
struct fwcrypt {
        int fd;                                    /*!< /dev/crypto */
        uint32_t ses_hash;                         /*!< SHA-256 session */
        uint32_t ses_aes;                          /*!< AES-256-CTR session (0: none) */
        uint8_t pub_key[FWCRYPT_PUBLIC_KEY_SIZE];  /*!< Ed25519 public key */
        uint8_t pub_key_id[FWCRYPT_KEY_ID_SIZE];   /*!< ID of public key */
        uint8_t aes_key_id[FWCRYPT_KEY_ID_SIZE];   /*!< ID of AES key */
        uint8_t iv[FWCRYPT_IV_SIZE];               /*!< counter block */
        uint8_t header[FWCRYPT_HEADER_SIZE];       /*!< header of file */
        uint8_t digest[SHA256_SIZE];               /*!< SHA-256 of pass 1 */
        uint8_t digest2[SHA256_SIZE];              /*!< SHA-256 of pass 2 */
        uint8_t signature[FWCRYPT_SIGNATURE_SIZE]; /*!< signature of file */
        uint8_t *in;                               /*!< input buffer */
        uint8_t *out;                              /*!< output buffer */
};

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local object definitions
==============================================================================*/

/*==============================================================================
  Exported object definitions
==============================================================================*/

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  Allocate I/O buffer aligned to data cache line (DMA of CRYPTO and
 *         block devices without bounce buffers).
 *
 * @param  size         buffer size
 *
 * @return Buffer or NULL.
 */
//==============================================================================
static void *buffer_alloc(size_t size)
{
        long line = sysconf(_SC_LEVEL1_DCACHE_LINESIZE);
        size_t align = (line > (long)sizeof(void *)) ? (size_t)line : sizeof(void *);

        void *buf = NULL;
        return (posix_memalign(&buf, align, size) == 0) ? buf : NULL;
}

//==============================================================================
/**
 * @brief  Wipe memory (not removed by optimization).
 *
 * @param  ptr          memory
 * @param  len          length
 */
//==============================================================================
static void wipe(void *ptr, size_t len)
{
        volatile uint8_t *p = ptr;

        while (len--) {
                *p++ = 0;
        }
}

//==============================================================================
/**
 * @brief  Compare memory in constant time.
 *
 * @return true when equal.
 */
//==============================================================================
static bool equal(const uint8_t *a, const uint8_t *b, size_t len)
{
        uint8_t d = 0;

        for (size_t i = 0; i < len; i++) {
                d |= a[i] ^ b[i];
        }

        return d == 0;
}

//==============================================================================
/**
 * @brief  Read little endian number.
 */
//==============================================================================
static uint64_t get_le(const uint8_t *p, int n)
{
        uint64_t v = 0;

        while (n--) {
                v = (v << 8) | p[n];
        }

        return v;
}

//==============================================================================
/**
 * @brief  Read exactly len bytes.
 *
 * @return 0 or errno value (EINVAL: end of file, file too short).
 */
//==============================================================================
static int read_all(int fd, void *buf, size_t len)
{
        uint8_t *p = buf;

        while (len) {
                ssize_t n = read(fd, p, len);
                if (n < 0) {
                        return errno ? errno : EIO;
                }

                if (n == 0) {
                        return EINVAL;
                }

                p += n;
                len -= n;
        }

        return 0;
}

//==============================================================================
/**
 * @brief  SHA-256 by /dev/crypto: one part of multi-part hash.
 *
 * @param  ctx          context
 * @param  data         data (NULL with len 0: final)
 * @param  len          length
 * @param  first        first part (reset)
 * @param  digest       result (final part) or NULL
 *
 * @return 0 or errno value.
 */
//==============================================================================
static int hash(fwcrypt_t *ctx, const uint8_t *data, size_t len, bool first, uint8_t *digest)
{
        struct crypt_op op;
        memset(&op, 0, sizeof(op));

        op.ses = ctx->ses_hash;
        op.op = COP_ENCRYPT;
        op.flags = digest ? COP_FLAG_FINAL : (COP_FLAG_UPDATE | (first ? COP_FLAG_RESET : 0));
        op.len = len;
        op.src = (uint8_t *)data;
        op.mac = digest;

        return (ioctl(ctx->fd, CIOCCRYPT, &op) == 0) ? 0 : (errno ? errno : EIO);
}

//==============================================================================
/**
 * @brief  SHA-256 of buffer (key IDs).
 *
 * @param  ctx          context
 * @param  data         data
 * @param  len          length
 * @param  digest       result
 *
 * @return 0 or errno value.
 */
//==============================================================================
static int hash_once(fwcrypt_t *ctx, const uint8_t *data, size_t len, uint8_t *digest)
{
        int err = hash(ctx, data, len, true, NULL);
        if (not err) {
                err = hash(ctx, NULL, 0, false, digest);
        }

        return err;
}

//==============================================================================
/**
 * @brief  Create session of /dev/crypto.
 *
 * @return Session or 0 on error (errno is set).
 */
//==============================================================================
static uint32_t session(int fd, uint32_t cipher, uint32_t mac, const uint8_t *key, size_t keylen)
{
        struct session_op sess;
        memset(&sess, 0, sizeof(sess));

        sess.cipher = cipher;
        sess.mac = mac;
        sess.key = (uint8_t *)key;
        sess.keylen = keylen;

        return (ioctl(fd, CIOCGSESSION, &sess) == 0) ? sess.ses : 0;
}

//==============================================================================
/**
 * @brief  Parse header.
 *
 * @param  hdr          header
 * @param  info         information
 *
 * @return 0 or EINVAL.
 */
//==============================================================================
static int parse_header(const uint8_t *hdr, fwcrypt_info_t *info)
{
        memset(info, 0, sizeof(*info));

        if (memcmp(hdr, FWCRYPT_MAGIC, 8) != 0) {
                return EINVAL;
        }

        info->format = get_le(&hdr[8], 2);
        uint16_t hdr_size = get_le(&hdr[10], 2);
        info->cipher = hdr[12];
        info->signature = hdr[13];
        info->size = get_le(&hdr[16], 8);
        info->fw_version = get_le(&hdr[24], 4);
        info->flags = get_le(&hdr[28], 4);
        memcpy(info->iv, &hdr[32], FWCRYPT_IV_SIZE);
        memcpy(info->aes_key_id, &hdr[48], FWCRYPT_KEY_ID_SIZE);
        memcpy(info->sign_key_id, &hdr[56], FWCRYPT_KEY_ID_SIZE);

        if ((info->format != FWCRYPT_FORMAT_VERSION) or (hdr_size != FWCRYPT_HEADER_SIZE) or
                (info->cipher != FWCRYPT_CIPHER_AES_256_CTR) or
                (info->signature != FWCRYPT_SIGNATURE_ED25519_SHA256) or (info->size > MAX_PAYLOAD_SIZE)) {
                return EINVAL;
        }

        return 0;
}

//==============================================================================
/**
 * @brief  Open file and read header.
 *
 * @param  path         file
 * @param  header       header buffer
 * @param  info         information
 * @param  fd           file descriptor (output)
 *
 * @return 0 or errno value.
 */
//==============================================================================
static int open_file(const char *path, uint8_t *header, fwcrypt_info_t *info, int *fd)
{
        if (not path or not info) {
                return EINVAL;
        }

        *fd = open(path, O_RDONLY);
        if (*fd < 0) {
                return errno ? errno : ENOENT;
        }

        int err = read_all(*fd, header, FWCRYPT_HEADER_SIZE);
        if (not err) {
                err = parse_header(header, info);
        }

        if (err) {
                close(*fd);
                *fd = -1;
        }

        return err;
}

//==============================================================================
/**
 * @brief  Pass of file: hash of header and payload, optionally decryption.
 *         Position of file is after header (header is in ctx->header).
 *
 * @param  ctx          context
 * @param  fd           file
 * @param  size         payload size
 * @param  digest       result
 * @param  output       output of plain text (NULL: only hash)
 * @param  arg          argument of output
 *
 * @return 0 or errno value.
 */
//==============================================================================
static int pass(fwcrypt_t *ctx, int fd, uint64_t size, uint8_t *digest, fwcrypt_output_t output, void *arg)
{
        int err = hash(ctx, ctx->header, FWCRYPT_HEADER_SIZE, true, NULL);
        uint64_t offset = 0;

        while (not err and (offset < size)) {
                size_t n = ((size - offset) > CHUNK_SIZE) ? CHUNK_SIZE : (size_t)(size - offset);

                err = read_all(fd, ctx->in, n);
                if (err) {
                        break;
                }

                err = hash(ctx, ctx->in, n, false, NULL);
                if (err) {
                        break;
                }

                if (output) {
                        struct crypt_op op;
                        memset(&op, 0, sizeof(op));
                        op.ses = ctx->ses_aes;
                        op.op = COP_DECRYPT;
                        op.flags = COP_FLAG_WRITE_IV;
                        op.len = n;
                        op.src = ctx->in;
                        op.dst = ctx->out;
                        op.iv = ctx->iv;

                        if (ioctl(ctx->fd, CIOCCRYPT, &op) != 0) {
                                err = errno ? errno : EIO;
                                break;
                        }

                        err = output(arg, offset, ctx->out, n);
                }

                offset += n;
        }

        if (not err) {
                err = hash(ctx, NULL, 0, false, digest);
        }

        if (ctx->out) {
                wipe(ctx->out, CHUNK_SIZE);
        }

        return err;
}

//==============================================================================
/**
 * @brief  Pass 1: hash of file and verification of signature.
 *
 * @param  ctx          context
 * @param  fd           file (position after header)
 * @param  info         information
 *
 * @return 0 or errno value.
 */
//==============================================================================
static int verify_pass(fwcrypt_t *ctx, int fd, const fwcrypt_info_t *info)
{
        if (not equal(info->sign_key_id, ctx->pub_key_id, FWCRYPT_KEY_ID_SIZE)) {
                return EACCES;
        }

        int err = pass(ctx, fd, info->size, ctx->digest, NULL, NULL);

        if (not err) {
                err = read_all(fd, ctx->signature, FWCRYPT_SIGNATURE_SIZE);
        }

        if (not err) {
                err = ed25519_verify(ctx->signature, ctx->digest, SHA256_SIZE, ctx->pub_key);
        }

        return err;
}

//==============================================================================
/**
 * @brief  Create context: open /dev/crypto and create sessions.
 *
 * @param  aes_key      AES-256 key (32 bytes), NULL: only verification
 * @param  pub_key      Ed25519 public key (32 bytes)
 *
 * @return Context or NULL on error (errno is set).
 */
//==============================================================================
fwcrypt_t *fwcrypt_new(const uint8_t *aes_key, const uint8_t *pub_key)
{
        if (not pub_key) {
                errno = EINVAL;
                return NULL;
        }

        fwcrypt_t *ctx = calloc(1, sizeof(fwcrypt_t));
        if (not ctx) {
                errno = ENOMEM;
                return NULL;
        }

        int err = 0;

        ctx->fd = open(FWCRYPT_CRYPTO_DEVICE, O_RDWR);
        if (ctx->fd < 0) {
                err = errno ? errno : ENODEV;
                goto finish;
        }

        ctx->in = buffer_alloc(CHUNK_SIZE);
        if (not ctx->in) {
                err = ENOMEM;
                goto finish;
        }

        ctx->ses_hash = session(ctx->fd, 0, CRYPTO_SHA2_256, NULL, 0);
        if (not ctx->ses_hash) {
                err = errno ? errno : EIO;
                goto finish;
        }

        memcpy(ctx->pub_key, pub_key, FWCRYPT_PUBLIC_KEY_SIZE);
        err = hash_once(ctx, ctx->pub_key, FWCRYPT_PUBLIC_KEY_SIZE, ctx->digest);
        if (err) {
                goto finish;
        }
        memcpy(ctx->pub_key_id, ctx->digest, FWCRYPT_KEY_ID_SIZE);

        if (aes_key) {
                ctx->out = buffer_alloc(CHUNK_SIZE);
                if (not ctx->out) {
                        err = ENOMEM;
                        goto finish;
                }

                ctx->ses_aes = session(ctx->fd, CRYPTO_AES_CTR, 0, aes_key, FWCRYPT_AES_KEY_SIZE);
                if (not ctx->ses_aes) {
                        err = errno ? errno : EIO;
                        goto finish;
                }

                err = hash_once(ctx, aes_key, FWCRYPT_AES_KEY_SIZE, ctx->digest);
                if (err) {
                        goto finish;
                }
                memcpy(ctx->aes_key_id, ctx->digest, FWCRYPT_KEY_ID_SIZE);
        }

finish:
        wipe(ctx->digest, sizeof(ctx->digest));

        if (err) {
                fwcrypt_delete(ctx);
                errno = err;
                return NULL;
        }

        return ctx;
}

//==============================================================================
/**
 * @brief  Release context (keys are wiped).
 *
 * @param  ctx          context (NULL is allowed)
 */
//==============================================================================
void fwcrypt_delete(fwcrypt_t *ctx)
{
        if (not ctx) {
                return;
        }

        if (ctx->fd >= 0) {
                if (ctx->ses_hash) {
                        ioctl(ctx->fd, CIOCFSESSION, &ctx->ses_hash);
                }

                if (ctx->ses_aes) {
                        ioctl(ctx->fd, CIOCFSESSION, &ctx->ses_aes);
                }

                close(ctx->fd);
        }

        if (ctx->in) {
                free(ctx->in);
        }

        if (ctx->out) {
                wipe(ctx->out, CHUNK_SIZE);
                free(ctx->out);
        }

        wipe(ctx, sizeof(*ctx));
        free(ctx);
}

//==============================================================================
/**
 * @brief  Read header of file (no verification).
 *
 * @param  path         file or device
 * @param  info         information
 *
 * @return 0 or errno value.
 */
//==============================================================================
int fwcrypt_read_info(const char *path, fwcrypt_info_t *info)
{
        uint8_t header[FWCRYPT_HEADER_SIZE];
        int fd = -1;

        int err = open_file(path, header, info, &fd);
        if (not err) {
                close(fd);
        }

        return err;
}

//==============================================================================
/**
 * @brief  Verify signature of file.
 *
 * @param  ctx          context
 * @param  path         file or device
 * @param  info         information (can be NULL)
 *
 * @return 0 or errno value.
 */
//==============================================================================
int fwcrypt_verify(fwcrypt_t *ctx, const char *path, fwcrypt_info_t *info)
{
        if (not ctx) {
                return EINVAL;
        }

        fwcrypt_info_t tmp;
        if (not info) {
                info = &tmp;
        }

        int fd = -1;
        int err = open_file(path, ctx->header, info, &fd);
        if (not err) {
                err = verify_pass(ctx, fd, info);
                close(fd);
        }

        return err;
}

//==============================================================================
/**
 * @brief  Verify and decrypt file.
 *
 * @param  ctx          context (with AES key)
 * @param  path         file or device
 * @param  output       output of plain text
 * @param  arg          argument of output
 * @param  info         information (can be NULL)
 *
 * @return 0 or errno value.
 */
//==============================================================================
int fwcrypt_decrypt(fwcrypt_t *ctx, const char *path, fwcrypt_output_t output, void *arg,
        fwcrypt_info_t *info)
{
        if (not ctx or not output or not ctx->ses_aes) {
                return EINVAL;
        }

        fwcrypt_info_t tmp;
        if (not info) {
                info = &tmp;
        }

        int fd = -1;
        int err = open_file(path, ctx->header, info, &fd);
        if (err) {
                return err;
        }

        if (not equal(info->aes_key_id, ctx->aes_key_id, FWCRYPT_KEY_ID_SIZE)) {
                err = EPERM;
        }

        /* pass 1: signature */
        if (not err) {
                err = verify_pass(ctx, fd, info);
        }

        /* pass 2: header read again (the same as verified), decryption */
        if (not err) {
                uint8_t header[FWCRYPT_HEADER_SIZE];
                memcpy(header, ctx->header, sizeof(header));

                if (lseek(fd, 0, SEEK_SET) != 0) {
                        err = errno ? errno : EIO;
                } else {
                        err = read_all(fd, ctx->header, FWCRYPT_HEADER_SIZE);
                }

                if (not err and not equal(header, ctx->header, sizeof(header))) {
                        err = EACCES;
                }
        }

        if (not err) {
                memcpy(ctx->iv, info->iv, FWCRYPT_IV_SIZE);
                err = pass(ctx, fd, info->size, ctx->digest2, output, arg);
                wipe(ctx->iv, sizeof(ctx->iv));
        }

        if (not err and not equal(ctx->digest, ctx->digest2, SHA256_SIZE)) {
                err = EACCES;
        }

        close(fd);

        return err;
}

//==============================================================================
/**
 * @brief  Output of fwcrypt_decrypt_to_file(): write to file.
 */
//==============================================================================
static int file_output(void *arg, uint64_t offset, const void *data, size_t len)
{
        (void)offset;

        int fd = *(int *)arg;
        const uint8_t *p = data;

        while (len) {
                ssize_t n = write(fd, p, len);
                if (n <= 0) {
                        return errno ? errno : EIO;
                }

                p += n;
                len -= n;
        }

        return 0;
}

//==============================================================================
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
//==============================================================================
int fwcrypt_decrypt_to_file(fwcrypt_t *ctx, const char *path, const char *out_path, fwcrypt_info_t *info)
{
        if (not out_path) {
                return EINVAL;
        }

        int fd = open(out_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd < 0) {
                return errno ? errno : EIO;
        }

        int err = fwcrypt_decrypt(ctx, path, file_output, &fd, info);

        if (close(fd) != 0 and not err) {
                err = errno ? errno : EIO;
        }

        if (err) {
                unlink(out_path);
        }

        return err;
}

/*==============================================================================
  End of file
==============================================================================*/
