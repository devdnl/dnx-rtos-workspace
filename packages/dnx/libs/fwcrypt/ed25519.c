/*==============================================================================
File    ed25519.c

Author  Daniel Zorychta

Brief   Ed25519 signature verification (RFC 8032), based on TweetNaCl.

        Arithmetic of the field, group and scalars comes from TweetNaCl
        (public domain, D. J. Bernstein, W. Janssen, T. Lange, P. Schwabe,
        S. Smetsers, B. van Gastel); SHA-512 rewritten, working memory on heap,
        check of S < L added.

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
#include <string.h>
#include <errno.h>
#include <iso646.h>
#include "ed25519.h"

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define SHA512_BLOCK_SIZE  128
#define SHA512_DIGEST_SIZE 64

#define ROR64(x, n) (((x) >> (n)) | ((x) << (64 - (n))))

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
/** Element of field GF(2^255 - 19): 16 limbs of 16 bits. */
typedef int64_t gf[16];

/** SHA-512 context. */
typedef struct {
        uint64_t state[8];
        uint64_t total;
        uint8_t buf[SHA512_BLOCK_SIZE];
        size_t used;
        uint64_t w[80];
} sha512_t;

/** Working memory of verification (heap, small stack of programs). */
typedef struct {
        sha512_t sha;
        gf p[4];
        gf q[4];
        gf r[4];
        int64_t x[64];
        uint8_t h[SHA512_DIGEST_SIZE];
        uint8_t t[32];
} work_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local object definitions
==============================================================================*/
// clang-format off
static const uint64_t SHA512_K[80] = {
        0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL,
        0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL, 0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL,
        0xd807aa98a3030242ULL, 0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
        0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL, 0xc19bf174cf692694ULL,
        0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL, 0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL,
        0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
        0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL,
        0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL, 0x06ca6351e003826fULL, 0x142929670a0e6e70ULL,
        0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
        0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL, 0x92722c851482353bULL,
        0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL, 0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL,
        0xd192e819d6ef5218ULL, 0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
        0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL,
        0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL, 0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL,
        0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
        0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL,
        0xca273eceea26619cULL, 0xd186b8c721c0c207ULL, 0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL,
        0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
        0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL, 0x431d67c49c100d4cULL,
        0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL, 0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL,
};

static const uint64_t SHA512_IV[8] = {
        0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
        0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL, 0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL,
};

static const gf gf0;
static const gf gf1 = {1};

/** d of the curve. */
static const gf D = {
        0x78a3, 0x1359, 0x4dca, 0x75eb, 0xd8ab, 0x4141, 0x0a4d, 0x0070,
        0xe898, 0x7779, 0x4079, 0x8cc7, 0xfe73, 0x2b6f, 0x6cee, 0x5203,
};

/** 2 * d. */
static const gf D2 = {
        0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0,
        0xd130, 0xeef3, 0x80f2, 0x198e, 0xfce7, 0x56df, 0xd9dc, 0x2406,
};

/** Base point. */
static const gf X = {
        0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c,
        0xdc5c, 0xfdd6, 0xe231, 0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169,
};

static const gf Y = {
        0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666,
        0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666,
};

/** sqrt(-1). */
static const gf I = {
        0xa0b0, 0x4a0e, 0x1b27, 0xc4ee, 0xe478, 0xad2f, 0x1806, 0x2f43,
        0xd7a7, 0x3dfb, 0x0099, 0x2b4d, 0xdf0b, 0x4fc1, 0x2480, 0x2b83,
};

/** Order of the group (little endian). */
static const uint8_t L[32] = {
        0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10,
};
// clang-format on

/*==============================================================================
  Exported object definitions
==============================================================================*/

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  SHA-512: process one block.
 *
 * @param  ctx          context
 * @param  blk          block of 128 bytes
 */
//==============================================================================
static void sha512_block(sha512_t *ctx, const uint8_t *blk)
{
        uint64_t *w = ctx->w;

        for (int i = 0; i < 16; i++) {
                uint64_t v = 0;
                for (int j = 0; j < 8; j++) {
                        v = (v << 8) | blk[8 * i + j];
                }
                w[i] = v;
        }

        for (int i = 16; i < 80; i++) {
                uint64_t s0 = ROR64(w[i - 15], 1) ^ ROR64(w[i - 15], 8) ^ (w[i - 15] >> 7);
                uint64_t s1 = ROR64(w[i - 2], 19) ^ ROR64(w[i - 2], 61) ^ (w[i - 2] >> 6);
                w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }

        uint64_t a = ctx->state[0], b = ctx->state[1], c = ctx->state[2], d = ctx->state[3];
        uint64_t e = ctx->state[4], f = ctx->state[5], g = ctx->state[6], h = ctx->state[7];

        for (int i = 0; i < 80; i++) {
                uint64_t S1 = ROR64(e, 14) ^ ROR64(e, 18) ^ ROR64(e, 41);
                uint64_t ch = (e & f) ^ (~e & g);
                uint64_t t1 = h + S1 + ch + SHA512_K[i] + w[i];
                uint64_t S0 = ROR64(a, 28) ^ ROR64(a, 34) ^ ROR64(a, 39);
                uint64_t maj = (a & b) ^ (a & c) ^ (b & c);
                uint64_t t2 = S0 + maj;

                h = g;
                g = f;
                f = e;
                e = d + t1;
                d = c;
                c = b;
                b = a;
                a = t1 + t2;
        }

        ctx->state[0] += a;
        ctx->state[1] += b;
        ctx->state[2] += c;
        ctx->state[3] += d;
        ctx->state[4] += e;
        ctx->state[5] += f;
        ctx->state[6] += g;
        ctx->state[7] += h;
}

//==============================================================================
/**
 * @brief  SHA-512: initialize context.
 *
 * @param  ctx          context
 */
//==============================================================================
static void sha512_init(sha512_t *ctx)
{
        memcpy(ctx->state, SHA512_IV, sizeof(ctx->state));
        ctx->total = 0;
        ctx->used = 0;
}

//==============================================================================
/**
 * @brief  SHA-512: add data.
 *
 * @param  ctx          context
 * @param  data         data
 * @param  len          length
 */
//==============================================================================
static void sha512_update(sha512_t *ctx, const uint8_t *data, size_t len)
{
        ctx->total += len;

        while (len) {
                size_t n = SHA512_BLOCK_SIZE - ctx->used;
                if (n > len) {
                        n = len;
                }

                memcpy(&ctx->buf[ctx->used], data, n);
                ctx->used += n;
                data += n;
                len -= n;

                if (ctx->used == SHA512_BLOCK_SIZE) {
                        sha512_block(ctx, ctx->buf);
                        ctx->used = 0;
                }
        }
}

//==============================================================================
/**
 * @brief  SHA-512: finish and write digest.
 *
 * @param  ctx          context
 * @param  out          digest (64 bytes)
 */
//==============================================================================
static void sha512_final(sha512_t *ctx, uint8_t *out)
{
        uint64_t bits = ctx->total * 8;

        ctx->buf[ctx->used++] = 0x80;

        if (ctx->used > SHA512_BLOCK_SIZE - 16) {
                memset(&ctx->buf[ctx->used], 0, SHA512_BLOCK_SIZE - ctx->used);
                sha512_block(ctx, ctx->buf);
                ctx->used = 0;
        }

        memset(&ctx->buf[ctx->used], 0, SHA512_BLOCK_SIZE - ctx->used);

        for (int i = 0; i < 8; i++) {
                ctx->buf[SHA512_BLOCK_SIZE - 1 - i] = bits >> (8 * i);
        }

        sha512_block(ctx, ctx->buf);

        for (int i = 0; i < 8; i++) {
                for (int j = 0; j < 8; j++) {
                        out[8 * i + j] = ctx->state[i] >> (56 - 8 * j);
                }
        }
}

//==============================================================================
/**
 * @brief  Compare 32 bytes in constant time.
 *
 * @param  a            data a
 * @param  b            data b
 *
 * @return 0 when equal, otherwise -1.
 */
//==============================================================================
static int verify32(const uint8_t *a, const uint8_t *b)
{
        unsigned d = 0;

        for (int i = 0; i < 32; i++) {
                d |= a[i] ^ b[i];
        }

        return (1 & ((d - 1) >> 8)) - 1;
}

//==============================================================================
/**
 * @brief  Copy field element.
 */
//==============================================================================
static void set25519(gf r, const gf a)
{
        for (int i = 0; i < 16; i++) {
                r[i] = a[i];
        }
}

//==============================================================================
/**
 * @brief  Carry of field element.
 */
//==============================================================================
static void car25519(gf o)
{
        for (int i = 0; i < 16; i++) {
                o[i] += ((int64_t)1 << 16);
                int64_t c = o[i] >> 16;
                o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
                o[i] -= c * ((int64_t)1 << 16);
        }
}

//==============================================================================
/**
 * @brief  Conditional swap of field elements (constant time).
 */
//==============================================================================
static void sel25519(gf p, gf q, int b)
{
        int64_t c = ~(b - 1);

        for (int i = 0; i < 16; i++) {
                int64_t t = c & (p[i] ^ q[i]);
                p[i] ^= t;
                q[i] ^= t;
        }
}

//==============================================================================
/**
 * @brief  Pack field element to 32 bytes.
 */
//==============================================================================
static void pack25519(uint8_t *o, const gf n)
{
        gf m, t;

        set25519(t, n);
        car25519(t);
        car25519(t);
        car25519(t);

        for (int j = 0; j < 2; j++) {
                m[0] = t[0] - 0xffed;
                for (int i = 1; i < 15; i++) {
                        m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
                        m[i - 1] &= 0xffff;
                }
                m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
                int b = (m[15] >> 16) & 1;
                m[14] &= 0xffff;
                sel25519(t, m, 1 - b);
        }

        for (int i = 0; i < 16; i++) {
                o[2 * i] = t[i] & 0xff;
                o[2 * i + 1] = t[i] >> 8;
        }
}

//==============================================================================
/**
 * @brief  Compare field elements.
 *
 * @return 0 when equal.
 */
//==============================================================================
static int neq25519(const gf a, const gf b)
{
        uint8_t c[32], d[32];

        pack25519(c, a);
        pack25519(d, b);

        return verify32(c, d);
}

//==============================================================================
/**
 * @brief  Parity of field element.
 */
//==============================================================================
static uint8_t par25519(const gf a)
{
        uint8_t d[32];

        pack25519(d, a);

        return d[0] & 1;
}

//==============================================================================
/**
 * @brief  Unpack field element from 32 bytes.
 */
//==============================================================================
static void unpack25519(gf o, const uint8_t *n)
{
        for (int i = 0; i < 16; i++) {
                o[i] = n[2 * i] + ((int64_t)n[2 * i + 1] << 8);
        }

        o[15] &= 0x7fff;
}

//==============================================================================
/**
 * @brief  Addition of field elements.
 */
//==============================================================================
static void A(gf o, const gf a, const gf b)
{
        for (int i = 0; i < 16; i++) {
                o[i] = a[i] + b[i];
        }
}

//==============================================================================
/**
 * @brief  Subtraction of field elements.
 */
//==============================================================================
static void Z(gf o, const gf a, const gf b)
{
        for (int i = 0; i < 16; i++) {
                o[i] = a[i] - b[i];
        }
}

//==============================================================================
/**
 * @brief  Multiplication of field elements.
 */
//==============================================================================
static void M(gf o, const gf a, const gf b)
{
        int64_t t[31];

        for (int i = 0; i < 31; i++) {
                t[i] = 0;
        }

        for (int i = 0; i < 16; i++) {
                for (int j = 0; j < 16; j++) {
                        t[i + j] += a[i] * b[j];
                }
        }

        for (int i = 0; i < 15; i++) {
                t[i] += 38 * t[i + 16];
        }

        for (int i = 0; i < 16; i++) {
                o[i] = t[i];
        }

        car25519(o);
        car25519(o);
}

//==============================================================================
/**
 * @brief  Square of field element.
 */
//==============================================================================
static void S(gf o, const gf a)
{
        M(o, a, a);
}

//==============================================================================
/**
 * @brief  Power (p - 5) / 8 of field element.
 */
//==============================================================================
static void pow2523(gf o, const gf i)
{
        gf c;

        set25519(c, i);

        for (int a = 250; a >= 0; a--) {
                S(c, c);
                if (a != 1) {
                        M(c, c, i);
                }
        }

        set25519(o, c);
}

//==============================================================================
/**
 * @brief  Inverse of field element.
 */
//==============================================================================
static void inv25519(gf o, const gf i)
{
        gf c;

        set25519(c, i);

        for (int a = 253; a >= 0; a--) {
                S(c, c);
                if ((a != 2) and (a != 4)) {
                        M(c, c, i);
                }
        }

        set25519(o, c);
}

//==============================================================================
/**
 * @brief  Addition of points (extended coordinates): p = p + q.
 */
//==============================================================================
static void add(gf p[4], gf q[4])
{
        gf a, b, c, d, t, e, f, g, h;

        Z(a, p[1], p[0]);
        Z(t, q[1], q[0]);
        M(a, a, t);
        A(b, p[0], p[1]);
        A(t, q[0], q[1]);
        M(b, b, t);
        M(c, p[3], q[3]);
        M(c, c, D2);
        M(d, p[2], q[2]);
        A(d, d, d);
        Z(e, b, a);
        Z(f, d, c);
        A(g, d, c);
        A(h, b, a);

        M(p[0], e, f);
        M(p[1], h, g);
        M(p[2], g, f);
        M(p[3], e, h);
}

//==============================================================================
/**
 * @brief  Conditional swap of points.
 */
//==============================================================================
static void cswap(gf p[4], gf q[4], uint8_t b)
{
        for (int i = 0; i < 4; i++) {
                sel25519(p[i], q[i], b);
        }
}

//==============================================================================
/**
 * @brief  Pack point to 32 bytes.
 */
//==============================================================================
static void pack(uint8_t *r, gf p[4])
{
        gf tx, ty, zi;

        inv25519(zi, p[2]);
        M(tx, p[0], zi);
        M(ty, p[1], zi);
        pack25519(r, ty);
        r[31] ^= par25519(tx) << 7;
}

//==============================================================================
/**
 * @brief  Scalar multiplication: p = s * q (q is changed).
 */
//==============================================================================
static void scalarmult(gf p[4], gf q[4], const uint8_t *s)
{
        set25519(p[0], gf0);
        set25519(p[1], gf1);
        set25519(p[2], gf1);
        set25519(p[3], gf0);

        for (int i = 255; i >= 0; --i) {
                uint8_t b = (s[i / 8] >> (i & 7)) & 1;
                cswap(p, q, b);
                add(q, p);
                add(p, p);
                cswap(p, q, b);
        }
}

//==============================================================================
/**
 * @brief  Scalar multiplication of base point: p = s * B (q is work area).
 */
//==============================================================================
static void scalarbase(gf p[4], gf q[4], const uint8_t *s)
{
        set25519(q[0], X);
        set25519(q[1], Y);
        set25519(q[2], gf1);
        M(q[3], X, Y);
        scalarmult(p, q, s);
}

//==============================================================================
/**
 * @brief  Reduce 64-byte number modulo L.
 *
 * @param  r            result (32 bytes)
 * @param  x            number (64 limbs of 8 bits, changed)
 */
//==============================================================================
static void modL(uint8_t *r, int64_t x[64])
{
        int64_t carry;
        int j;

        for (int i = 63; i >= 32; --i) {
                carry = 0;
                for (j = i - 32; j < i - 12; ++j) {
                        x[j] += carry - 16 * x[i] * L[j - (i - 32)];
                        carry = (x[j] + 128) >> 8;
                        x[j] -= carry * 256;
                }
                x[j] += carry;
                x[i] = 0;
        }

        carry = 0;
        for (j = 0; j < 32; j++) {
                x[j] += carry - (x[31] >> 4) * L[j];
                carry = x[j] >> 8;
                x[j] &= 255;
        }

        for (j = 0; j < 32; j++) {
                x[j] -= carry * L[j];
        }

        for (int i = 0; i < 32; i++) {
                x[i + 1] += x[i] >> 8;
                r[i] = x[i] & 255;
        }
}

//==============================================================================
/**
 * @brief  Unpack point and negate it.
 *
 * @return 0 on success, -1 when point is not valid.
 */
//==============================================================================
static int unpackneg(gf r[4], const uint8_t p[32])
{
        gf t, chk, num, den, den2, den4, den6;

        set25519(r[2], gf1);
        unpack25519(r[1], p);
        S(num, r[1]);
        M(den, num, D);
        Z(num, num, r[2]);
        A(den, r[2], den);

        S(den2, den);
        S(den4, den2);
        M(den6, den4, den2);
        M(t, den6, num);
        M(t, t, den);

        pow2523(t, t);
        M(t, t, num);
        M(t, t, den);
        M(t, t, den);
        M(r[0], t, den);

        S(chk, r[0]);
        M(chk, chk, den);
        if (neq25519(chk, num)) {
                M(r[0], r[0], I);
        }

        S(chk, r[0]);
        M(chk, chk, den);
        if (neq25519(chk, num)) {
                return -1;
        }

        if (par25519(r[0]) == (p[31] >> 7)) {
                Z(r[0], gf0, r[0]);
        }

        M(r[3], r[0], r[1]);

        return 0;
}

//==============================================================================
/**
 * @brief  Check that scalar S of signature is less than L.
 *
 * @param  s            scalar (32 bytes, little endian)
 *
 * @return 1 when S < L, otherwise 0.
 */
//==============================================================================
static int scalar_is_canonical(const uint8_t *s)
{
        for (int i = 31; i >= 0; i--) {
                if (s[i] < L[i]) {
                        return 1;
                }
                if (s[i] > L[i]) {
                        return 0;
                }
        }

        return 0;
}

//==============================================================================
/**
 * @brief  Verify Ed25519 signature.
 *
 * @param  sig          signature (64 bytes)
 * @param  msg          message
 * @param  len          message length
 * @param  pub          public key (32 bytes)
 *
 * @return 0 when signature is valid, EACCES when signature is not valid,
 *         ENOMEM when there is no free memory.
 */
//==============================================================================
int ed25519_verify(const uint8_t sig[ED25519_SIGNATURE_SIZE], const uint8_t *msg, size_t len,
        const uint8_t pub[ED25519_PUBLIC_KEY_SIZE])
{
        if (not sig or not pub or (not msg and len)) {
                return EACCES;
        }

        if (not scalar_is_canonical(&sig[32])) {
                return EACCES;
        }

        work_t *w = malloc(sizeof(work_t));
        if (not w) {
                return ENOMEM;
        }

        int err = EACCES;

        if (unpackneg(w->q, pub) == 0) {
                /* h = SHA-512(R || A || M) mod L */
                sha512_init(&w->sha);
                sha512_update(&w->sha, sig, 32);
                sha512_update(&w->sha, pub, 32);
                sha512_update(&w->sha, msg, len);
                sha512_final(&w->sha, w->h);

                for (int i = 0; i < 64; i++) {
                        w->x[i] = w->h[i];
                }
                modL(w->h, w->x);

                /* R' = h * (-A) + S * B */
                scalarmult(w->p, w->q, w->h);
                scalarbase(w->r, w->q, &sig[32]);
                add(w->p, w->r);
                pack(w->t, w->p);

                if (verify32(sig, w->t) == 0) {
                        err = 0;
                }
        }

        memset(w, 0, sizeof(work_t));
        free(w);

        return err;
}

/*==============================================================================
  End of file
==============================================================================*/
