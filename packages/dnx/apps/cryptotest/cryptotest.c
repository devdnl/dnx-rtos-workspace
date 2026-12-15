/*==============================================================================
File    cryptotest.c

Author  Daniel Zorychta

Brief   Test of cryptographic functions of /dev/crypto (CRYPTO driver,
        cryptodev API): known answers, errors, speed (option -b).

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
#include <stdbool.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <crypto/cryptodev.h>
#include <dnx/misc.h>
#include <dnx/os.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define DEV        "/dev/crypto"
#define LONG_LEN   1000
#define BENCH_SIZE 4096
#define BENCH_MS   1000

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
typedef bool (*test_fn_t)(void);

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        int fd;
        int executed;
        int passed;
        int failed;
        u8_t out[128];
        u8_t buf[128];
        u8_t iv[16];
        u8_t msg[LONG_LEN];
        char error[96];
};

// clang-format off
static const u8_t ECB128_CT[16] = {
        0x69, 0xC4, 0xE0, 0xD8, 0x6A, 0x7B, 0x04, 0x30, 0xD8, 0xCD, 0xB7, 0x80,
        0x70, 0xB4, 0xC5, 0x5A};
static const u8_t ECB192_CT[16] = {
        0xDD, 0xA9, 0x7C, 0xA4, 0x86, 0x4C, 0xDF, 0xE0, 0x6E, 0xAF, 0x70, 0xA0,
        0xEC, 0x0D, 0x71, 0x91};
static const u8_t ECB256_CT[16] = {
        0x8E, 0xA2, 0xB7, 0xCA, 0x51, 0x67, 0x45, 0xBF, 0xEA, 0xFC, 0x49, 0x90,
        0x4B, 0x49, 0x60, 0x89};
static const u8_t SP_PT[64] = {
        0x6B, 0xC1, 0xBE, 0xE2, 0x2E, 0x40, 0x9F, 0x96, 0xE9, 0x3D, 0x7E, 0x11,
        0x73, 0x93, 0x17, 0x2A, 0xAE, 0x2D, 0x8A, 0x57, 0x1E, 0x03, 0xAC, 0x9C,
        0x9E, 0xB7, 0x6F, 0xAC, 0x45, 0xAF, 0x8E, 0x51, 0x30, 0xC8, 0x1C, 0x46,
        0xA3, 0x5C, 0xE4, 0x11, 0xE5, 0xFB, 0xC1, 0x19, 0x1A, 0x0A, 0x52, 0xEF,
        0xF6, 0x9F, 0x24, 0x45, 0xDF, 0x4F, 0x9B, 0x17, 0xAD, 0x2B, 0x41, 0x7B,
        0xE6, 0x6C, 0x37, 0x10};
static const u8_t SP_K128[16] = {
        0x2B, 0x7E, 0x15, 0x16, 0x28, 0xAE, 0xD2, 0xA6, 0xAB, 0xF7, 0x15, 0x88,
        0x09, 0xCF, 0x4F, 0x3C};
static const u8_t SP_K256[32] = {
        0x60, 0x3D, 0xEB, 0x10, 0x15, 0xCA, 0x71, 0xBE, 0x2B, 0x73, 0xAE, 0xF0,
        0x85, 0x7D, 0x77, 0x81, 0x1F, 0x35, 0x2C, 0x07, 0x3B, 0x61, 0x08, 0xD7,
        0x2D, 0x98, 0x10, 0xA3, 0x09, 0x14, 0xDF, 0xF4};
static const u8_t SP_IV[16] = {
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B,
        0x0C, 0x0D, 0x0E, 0x0F};
static const u8_t CBC128_CT[64] = {
        0x76, 0x49, 0xAB, 0xAC, 0x81, 0x19, 0xB2, 0x46, 0xCE, 0xE9, 0x8E, 0x9B,
        0x12, 0xE9, 0x19, 0x7D, 0x50, 0x86, 0xCB, 0x9B, 0x50, 0x72, 0x19, 0xEE,
        0x95, 0xDB, 0x11, 0x3A, 0x91, 0x76, 0x78, 0xB2, 0x73, 0xBE, 0xD6, 0xB8,
        0xE3, 0xC1, 0x74, 0x3B, 0x71, 0x16, 0xE6, 0x9E, 0x22, 0x22, 0x95, 0x16,
        0x3F, 0xF1, 0xCA, 0xA1, 0x68, 0x1F, 0xAC, 0x09, 0x12, 0x0E, 0xCA, 0x30,
        0x75, 0x86, 0xE1, 0xA7};
static const u8_t CBC256_CT[64] = {
        0xF5, 0x8C, 0x4C, 0x04, 0xD6, 0xE5, 0xF1, 0xBA, 0x77, 0x9E, 0xAB, 0xFB,
        0x5F, 0x7B, 0xFB, 0xD6, 0x9C, 0xFC, 0x4E, 0x96, 0x7E, 0xDB, 0x80, 0x8D,
        0x67, 0x9F, 0x77, 0x7B, 0xC6, 0x70, 0x2C, 0x7D, 0x39, 0xF2, 0x33, 0x69,
        0xA9, 0xD9, 0xBA, 0xCF, 0xA5, 0x30, 0xE2, 0x63, 0x04, 0x23, 0x14, 0x61,
        0xB2, 0xEB, 0x05, 0xE2, 0xC3, 0x9B, 0xE9, 0xFC, 0xDA, 0x6C, 0x19, 0x07,
        0x8C, 0x6A, 0x9D, 0x1B};
static const u8_t CTR_IV[16] = {
        0xF0, 0xF1, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA, 0xFB,
        0xFC, 0xFD, 0xFE, 0xFF};
static const u8_t CTR128_CT[64] = {
        0x87, 0x4D, 0x61, 0x91, 0xB6, 0x20, 0xE3, 0x26, 0x1B, 0xEF, 0x68, 0x64,
        0x99, 0x0D, 0xB6, 0xCE, 0x98, 0x06, 0xF6, 0x6B, 0x79, 0x70, 0xFD, 0xFF,
        0x86, 0x17, 0x18, 0x7B, 0xB9, 0xFF, 0xFD, 0xFF, 0x5A, 0xE4, 0xDF, 0x3E,
        0xDB, 0xD5, 0xD3, 0x5E, 0x5B, 0x4F, 0x09, 0x02, 0x0D, 0xB0, 0x3E, 0xAB,
        0x1E, 0x03, 0x1D, 0xDA, 0x2F, 0xBE, 0x03, 0xD1, 0x79, 0x21, 0x70, 0xA0,
        0xF3, 0x00, 0x9C, 0xEE};
static const u8_t CTR_IV2[16] = {
        0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFE};
static const u8_t CTR128_CT2[37] = {
        0xB3, 0x4C, 0xEE, 0xB0, 0x36, 0xA0, 0xA7, 0x1F, 0xEA, 0xBD, 0x6B, 0xF6,
        0x4E, 0x2F, 0x70, 0xF8, 0x35, 0xEB, 0x17, 0x51, 0xC4, 0x98, 0x9F, 0xA9,
        0x71, 0xD7, 0x47, 0xE1, 0x8A, 0x45, 0xC0, 0xC6, 0x23, 0x79, 0xE5, 0x36,
        0xCC};
static const u8_t CTR_IV2_NEXT[16] = {
        0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x09, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x01};
static const u8_t GCM2_K[16] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00};
static const u8_t GCM2_IV[12] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
static const u8_t GCM2_A[1] = {0};
static const u8_t GCM2_P[16] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00};
static const u8_t GCM2_CT[32] = {
        0x03, 0x88, 0xDA, 0xCE, 0x60, 0xB6, 0xA3, 0x92, 0xF3, 0x28, 0xC2, 0xB9,
        0x71, 0xB2, 0xFE, 0x78, 0xAB, 0x6E, 0x47, 0xD4, 0x2C, 0xEC, 0x13, 0xBD,
        0xF5, 0x3A, 0x67, 0xB2, 0x12, 0x57, 0xBD, 0xDF};
static const u8_t GCM3_K[16] = {
        0xFE, 0xFF, 0xE9, 0x92, 0x86, 0x65, 0x73, 0x1C, 0x6D, 0x6A, 0x8F, 0x94,
        0x67, 0x30, 0x83, 0x08};
static const u8_t GCM3_IV[12] = {
        0xCA, 0xFE, 0xBA, 0xBE, 0xFA, 0xCE, 0xDB, 0xAD, 0xDE, 0xCA, 0xF8, 0x88};
static const u8_t GCM3_A[1] = {0};
static const u8_t GCM3_P[64] = {
        0xD9, 0x31, 0x32, 0x25, 0xF8, 0x84, 0x06, 0xE5, 0xA5, 0x59, 0x09, 0xC5,
        0xAF, 0xF5, 0x26, 0x9A, 0x86, 0xA7, 0xA9, 0x53, 0x15, 0x34, 0xF7, 0xDA,
        0x2E, 0x4C, 0x30, 0x3D, 0x8A, 0x31, 0x8A, 0x72, 0x1C, 0x3C, 0x0C, 0x95,
        0x95, 0x68, 0x09, 0x53, 0x2F, 0xCF, 0x0E, 0x24, 0x49, 0xA6, 0xB5, 0x25,
        0xB1, 0x6A, 0xED, 0xF5, 0xAA, 0x0D, 0xE6, 0x57, 0xBA, 0x63, 0x7B, 0x39,
        0x1A, 0xAF, 0xD2, 0x55};
static const u8_t GCM3_CT[80] = {
        0x42, 0x83, 0x1E, 0xC2, 0x21, 0x77, 0x74, 0x24, 0x4B, 0x72, 0x21, 0xB7,
        0x84, 0xD0, 0xD4, 0x9C, 0xE3, 0xAA, 0x21, 0x2F, 0x2C, 0x02, 0xA4, 0xE0,
        0x35, 0xC1, 0x7E, 0x23, 0x29, 0xAC, 0xA1, 0x2E, 0x21, 0xD5, 0x14, 0xB2,
        0x54, 0x66, 0x93, 0x1C, 0x7D, 0x8F, 0x6A, 0x5A, 0xAC, 0x84, 0xAA, 0x05,
        0x1B, 0xA3, 0x0B, 0x39, 0x6A, 0x0A, 0xAC, 0x97, 0x3D, 0x58, 0xE0, 0x91,
        0x47, 0x3F, 0x59, 0x85, 0x4D, 0x5C, 0x2A, 0xF3, 0x27, 0xCD, 0x64, 0xA6,
        0x2C, 0xF3, 0x5A, 0xBD, 0x2B, 0xA6, 0xFA, 0xB4};
static const u8_t GCM4_K[16] = {
        0xFE, 0xFF, 0xE9, 0x92, 0x86, 0x65, 0x73, 0x1C, 0x6D, 0x6A, 0x8F, 0x94,
        0x67, 0x30, 0x83, 0x08};
static const u8_t GCM4_IV[12] = {
        0xCA, 0xFE, 0xBA, 0xBE, 0xFA, 0xCE, 0xDB, 0xAD, 0xDE, 0xCA, 0xF8, 0x88};
static const u8_t GCM4_A[20] = {
        0xFE, 0xED, 0xFA, 0xCE, 0xDE, 0xAD, 0xBE, 0xEF, 0xFE, 0xED, 0xFA, 0xCE,
        0xDE, 0xAD, 0xBE, 0xEF, 0xAB, 0xAD, 0xDA, 0xD2};
static const u8_t GCM4_P[60] = {
        0xD9, 0x31, 0x32, 0x25, 0xF8, 0x84, 0x06, 0xE5, 0xA5, 0x59, 0x09, 0xC5,
        0xAF, 0xF5, 0x26, 0x9A, 0x86, 0xA7, 0xA9, 0x53, 0x15, 0x34, 0xF7, 0xDA,
        0x2E, 0x4C, 0x30, 0x3D, 0x8A, 0x31, 0x8A, 0x72, 0x1C, 0x3C, 0x0C, 0x95,
        0x95, 0x68, 0x09, 0x53, 0x2F, 0xCF, 0x0E, 0x24, 0x49, 0xA6, 0xB5, 0x25,
        0xB1, 0x6A, 0xED, 0xF5, 0xAA, 0x0D, 0xE6, 0x57, 0xBA, 0x63, 0x7B, 0x39};
static const u8_t GCM4_CT[76] = {
        0x42, 0x83, 0x1E, 0xC2, 0x21, 0x77, 0x74, 0x24, 0x4B, 0x72, 0x21, 0xB7,
        0x84, 0xD0, 0xD4, 0x9C, 0xE3, 0xAA, 0x21, 0x2F, 0x2C, 0x02, 0xA4, 0xE0,
        0x35, 0xC1, 0x7E, 0x23, 0x29, 0xAC, 0xA1, 0x2E, 0x21, 0xD5, 0x14, 0xB2,
        0x54, 0x66, 0x93, 0x1C, 0x7D, 0x8F, 0x6A, 0x5A, 0xAC, 0x84, 0xAA, 0x05,
        0x1B, 0xA3, 0x0B, 0x39, 0x6A, 0x0A, 0xAC, 0x97, 0x3D, 0x58, 0xE0, 0x91,
        0x5B, 0xC9, 0x4F, 0xBC, 0x32, 0x21, 0xA5, 0xDB, 0x94, 0xFA, 0xE9, 0x5A,
        0xE7, 0x12, 0x1A, 0x47};
static const u8_t GCM6_K[16] = {
        0xFE, 0xFF, 0xE9, 0x92, 0x86, 0x65, 0x73, 0x1C, 0x6D, 0x6A, 0x8F, 0x94,
        0x67, 0x30, 0x83, 0x08};
static const u8_t GCM6_IV[60] = {
        0x05, 0x22, 0x3F, 0x5C, 0x79, 0x96, 0xB3, 0xD0, 0xED, 0x0A, 0x27, 0x44,
        0x61, 0x7E, 0x9B, 0xB8, 0xD5, 0xF2, 0x0F, 0x2C, 0x49, 0x66, 0x83, 0xA0,
        0xBD, 0xDA, 0xF7, 0x14, 0x31, 0x4E, 0x6B, 0x88, 0xA5, 0xC2, 0xDF, 0xFC,
        0x19, 0x36, 0x53, 0x70, 0x8D, 0xAA, 0xC7, 0xE4, 0x01, 0x1E, 0x3B, 0x58,
        0x75, 0x92, 0xAF, 0xCC, 0xE9, 0x06, 0x23, 0x40, 0x5D, 0x7A, 0x97, 0xB4};
static const u8_t GCM6_A[20] = {
        0xFE, 0xED, 0xFA, 0xCE, 0xDE, 0xAD, 0xBE, 0xEF, 0xFE, 0xED, 0xFA, 0xCE,
        0xDE, 0xAD, 0xBE, 0xEF, 0xAB, 0xAD, 0xDA, 0xD2};
static const u8_t GCM6_P[60] = {
        0xD9, 0x31, 0x32, 0x25, 0xF8, 0x84, 0x06, 0xE5, 0xA5, 0x59, 0x09, 0xC5,
        0xAF, 0xF5, 0x26, 0x9A, 0x86, 0xA7, 0xA9, 0x53, 0x15, 0x34, 0xF7, 0xDA,
        0x2E, 0x4C, 0x30, 0x3D, 0x8A, 0x31, 0x8A, 0x72, 0x1C, 0x3C, 0x0C, 0x95,
        0x95, 0x68, 0x09, 0x53, 0x2F, 0xCF, 0x0E, 0x24, 0x49, 0xA6, 0xB5, 0x25,
        0xB1, 0x6A, 0xED, 0xF5, 0xAA, 0x0D, 0xE6, 0x57, 0xBA, 0x63, 0x7B, 0x39};
static const u8_t GCM6_CT[76] = {
        0xB1, 0x6E, 0x5A, 0xBD, 0xF6, 0x7F, 0xFC, 0x35, 0xF3, 0xEE, 0x52, 0x0B,
        0x5A, 0xF5, 0xB5, 0x79, 0x38, 0xB9, 0x6F, 0x51, 0xA2, 0xF8, 0x8E, 0x35,
        0x05, 0x4D, 0x78, 0x33, 0xCE, 0xD3, 0x58, 0xA0, 0x5D, 0xDC, 0x5A, 0xB8,
        0xAD, 0xB1, 0x51, 0x0B, 0x90, 0x68, 0xC5, 0xEE, 0x59, 0xD9, 0xE9, 0x9D,
        0x69, 0x8F, 0xD8, 0x52, 0x63, 0x5E, 0xA0, 0xFD, 0xDE, 0x72, 0x5F, 0x19,
        0xB7, 0x65, 0x80, 0x62, 0xA9, 0x4E, 0x58, 0x55, 0xFE, 0xF7, 0x8A, 0xC2,
        0xA5, 0xDF, 0xFA, 0x51};
static const u8_t GCM16_K[32] = {
        0xFE, 0xFF, 0xE9, 0x92, 0x86, 0x65, 0x73, 0x1C, 0x6D, 0x6A, 0x8F, 0x94,
        0x67, 0x30, 0x83, 0x08, 0xFE, 0xFF, 0xE9, 0x92, 0x86, 0x65, 0x73, 0x1C,
        0x6D, 0x6A, 0x8F, 0x94, 0x67, 0x30, 0x83, 0x08};
static const u8_t GCM16_IV[12] = {
        0xCA, 0xFE, 0xBA, 0xBE, 0xFA, 0xCE, 0xDB, 0xAD, 0xDE, 0xCA, 0xF8, 0x88};
static const u8_t GCM16_A[20] = {
        0xFE, 0xED, 0xFA, 0xCE, 0xDE, 0xAD, 0xBE, 0xEF, 0xFE, 0xED, 0xFA, 0xCE,
        0xDE, 0xAD, 0xBE, 0xEF, 0xAB, 0xAD, 0xDA, 0xD2};
static const u8_t GCM16_P[60] = {
        0xD9, 0x31, 0x32, 0x25, 0xF8, 0x84, 0x06, 0xE5, 0xA5, 0x59, 0x09, 0xC5,
        0xAF, 0xF5, 0x26, 0x9A, 0x86, 0xA7, 0xA9, 0x53, 0x15, 0x34, 0xF7, 0xDA,
        0x2E, 0x4C, 0x30, 0x3D, 0x8A, 0x31, 0x8A, 0x72, 0x1C, 0x3C, 0x0C, 0x95,
        0x95, 0x68, 0x09, 0x53, 0x2F, 0xCF, 0x0E, 0x24, 0x49, 0xA6, 0xB5, 0x25,
        0xB1, 0x6A, 0xED, 0xF5, 0xAA, 0x0D, 0xE6, 0x57, 0xBA, 0x63, 0x7B, 0x39};
static const u8_t GCM16_CT[76] = {
        0x52, 0x2D, 0xC1, 0xF0, 0x99, 0x56, 0x7D, 0x07, 0xF4, 0x7F, 0x37, 0xA3,
        0x2A, 0x84, 0x42, 0x7D, 0x64, 0x3A, 0x8C, 0xDC, 0xBF, 0xE5, 0xC0, 0xC9,
        0x75, 0x98, 0xA2, 0xBD, 0x25, 0x55, 0xD1, 0xAA, 0x8C, 0xB0, 0x8E, 0x48,
        0x59, 0x0D, 0xBB, 0x3D, 0xA7, 0xB0, 0x8B, 0x10, 0x56, 0x82, 0x88, 0x38,
        0xC5, 0xF6, 0x1E, 0x63, 0x93, 0xBA, 0x7A, 0x0A, 0xBC, 0xC9, 0xF6, 0x62,
        0x76, 0xFC, 0x6E, 0xCE, 0x0F, 0x4E, 0x17, 0x68, 0xCD, 0xDF, 0x88, 0x53,
        0xBB, 0x2D, 0x55, 0x1B};
static const u8_t GCM_FULL_K[16] = {
        0xFE, 0xFF, 0xE9, 0x92, 0x86, 0x65, 0x73, 0x1C, 0x6D, 0x6A, 0x8F, 0x94,
        0x67, 0x30, 0x83, 0x08};
static const u8_t GCM_FULL_IV[12] = {
        0xCA, 0xFE, 0xBA, 0xBE, 0xFA, 0xCE, 0xDB, 0xAD, 0xDE, 0xCA, 0xF8, 0x88};
static const u8_t GCM_FULL_A[20] = {
        0xFE, 0xED, 0xFA, 0xCE, 0xDE, 0xAD, 0xBE, 0xEF, 0xFE, 0xED, 0xFA, 0xCE,
        0xDE, 0xAD, 0xBE, 0xEF, 0xAB, 0xAD, 0xDA, 0xD2};
static const u8_t GCM_FULL_P[64] = {
        0xD9, 0x31, 0x32, 0x25, 0xF8, 0x84, 0x06, 0xE5, 0xA5, 0x59, 0x09, 0xC5,
        0xAF, 0xF5, 0x26, 0x9A, 0x86, 0xA7, 0xA9, 0x53, 0x15, 0x34, 0xF7, 0xDA,
        0x2E, 0x4C, 0x30, 0x3D, 0x8A, 0x31, 0x8A, 0x72, 0x1C, 0x3C, 0x0C, 0x95,
        0x95, 0x68, 0x09, 0x53, 0x2F, 0xCF, 0x0E, 0x24, 0x49, 0xA6, 0xB5, 0x25,
        0xB1, 0x6A, 0xED, 0xF5, 0xAA, 0x0D, 0xE6, 0x57, 0xBA, 0x63, 0x7B, 0x39,
        0x1A, 0xAF, 0xD2, 0x55};
static const u8_t GCM_FULL_CT[80] = {
        0x42, 0x83, 0x1E, 0xC2, 0x21, 0x77, 0x74, 0x24, 0x4B, 0x72, 0x21, 0xB7,
        0x84, 0xD0, 0xD4, 0x9C, 0xE3, 0xAA, 0x21, 0x2F, 0x2C, 0x02, 0xA4, 0xE0,
        0x35, 0xC1, 0x7E, 0x23, 0x29, 0xAC, 0xA1, 0x2E, 0x21, 0xD5, 0x14, 0xB2,
        0x54, 0x66, 0x93, 0x1C, 0x7D, 0x8F, 0x6A, 0x5A, 0xAC, 0x84, 0xAA, 0x05,
        0x1B, 0xA3, 0x0B, 0x39, 0x6A, 0x0A, 0xAC, 0x97, 0x3D, 0x58, 0xE0, 0x91,
        0x47, 0x3F, 0x59, 0x85, 0xDA, 0x80, 0xCE, 0x83, 0x0C, 0xFD, 0xA0, 0x2D,
        0xA2, 0xA2, 0x18, 0xA1, 0x74, 0x4F, 0x4C, 0x76};
static const u8_t SHA1_ABC[20] = {
        0xA9, 0x99, 0x3E, 0x36, 0x47, 0x06, 0x81, 0x6A, 0xBA, 0x3E, 0x25, 0x71,
        0x78, 0x50, 0xC2, 0x6C, 0x9C, 0xD0, 0xD8, 0x9D};
static const u8_t SHA256_ABC[32] = {
        0xBA, 0x78, 0x16, 0xBF, 0x8F, 0x01, 0xCF, 0xEA, 0x41, 0x41, 0x40, 0xDE,
        0x5D, 0xAE, 0x22, 0x23, 0xB0, 0x03, 0x61, 0xA3, 0x96, 0x17, 0x7A, 0x9C,
        0xB4, 0x10, 0xFF, 0x61, 0xF2, 0x00, 0x15, 0xAD};
static const u8_t SHA1_EMPTY[20] = {
        0xDA, 0x39, 0xA3, 0xEE, 0x5E, 0x6B, 0x4B, 0x0D, 0x32, 0x55, 0xBF, 0xEF,
        0x95, 0x60, 0x18, 0x90, 0xAF, 0xD8, 0x07, 0x09};
static const u8_t SHA256_EMPTY[32] = {
        0xE3, 0xB0, 0xC4, 0x42, 0x98, 0xFC, 0x1C, 0x14, 0x9A, 0xFB, 0xF4, 0xC8,
        0x99, 0x6F, 0xB9, 0x24, 0x27, 0xAE, 0x41, 0xE4, 0x64, 0x9B, 0x93, 0x4C,
        0xA4, 0x95, 0x99, 0x1B, 0x78, 0x52, 0xB8, 0x55};
static const u8_t SHA1_LONG[20] = {
        0x42, 0x31, 0xA8, 0xA5, 0x0A, 0x10, 0xFA, 0x97, 0x58, 0xDB, 0x8E, 0xC7,
        0x1F, 0xDE, 0xF8, 0x55, 0xB7, 0x51, 0x04, 0x8A};
static const u8_t SHA256_LONG[32] = {
        0x1E, 0x9B, 0xC3, 0x8C, 0xBF, 0x86, 0x0B, 0x9E, 0xC3, 0x19, 0x18, 0xB0,
        0x65, 0xF9, 0xB5, 0x24, 0x76, 0xC5, 0x49, 0xA7, 0x82, 0xE0, 0xE7, 0x99,
        0x0B, 0xED, 0x8C, 0xE3, 0x86, 0x8D, 0x23, 0x71};
static const u8_t HMAC256_1[32] = {
        0xB0, 0x34, 0x4C, 0x61, 0xD8, 0xDB, 0x38, 0x53, 0x5C, 0xA8, 0xAF, 0xCE,
        0xAF, 0x0B, 0xF1, 0x2B, 0x88, 0x1D, 0xC2, 0x00, 0xC9, 0x83, 0x3D, 0xA7,
        0x26, 0xE9, 0x37, 0x6C, 0x2E, 0x32, 0xCF, 0xF7};
static const u8_t HMAC1_1[20] = {
        0xB6, 0x17, 0x31, 0x86, 0x55, 0x05, 0x72, 0x64, 0xE2, 0x8B, 0xC0, 0xB6,
        0xFB, 0x37, 0x8C, 0x8E, 0xF1, 0x46, 0xBE, 0x00};
static const u8_t HMAC256_6[32] = {
        0x60, 0xE4, 0x31, 0x59, 0x1E, 0xE0, 0xB6, 0x7F, 0x0D, 0x8A, 0x26, 0xAA,
        0xCB, 0xF5, 0xB7, 0x7F, 0x8E, 0x0B, 0xC6, 0x21, 0x37, 0x28, 0xC5, 0x14,
        0x05, 0x46, 0x04, 0x0F, 0x0E, 0xE3, 0x7F, 0x54};
static const u8_t HMAC256_LONG[32] = {
        0x13, 0x72, 0x8A, 0x6D, 0x34, 0x5B, 0x61, 0xEC, 0x4D, 0x69, 0x12, 0xD8,
        0x94, 0x63, 0x1F, 0x3E, 0x22, 0xF2, 0x12, 0xFE, 0xF5, 0xBA, 0x34, 0x29,
        0x90, 0x64, 0x32, 0x49, 0x92, 0xE1, 0x75, 0x09};
// clang-format on

static const u8_t ECB_PT[16] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB, 0xCC,
        0xDD, 0xEE, 0xFF};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(cryptotest, STACK_DEPTH_MEDIUM);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  Function sets error message of test.
 *
 * @param  text         message
 *
 * @return false.
 */
//==============================================================================
static bool fail(const char *text)
{
        snprintf(global->error, sizeof(global->error), "%s (errno %d)", text, errno);
        return false;
}

//==============================================================================
/**
 * @brief  Function creates session.
 *
 * @param  cipher       cipher (0: hash)
 * @param  key          key of cipher
 * @param  keylen       key length
 * @param  mac          hash/MAC (0: cipher)
 * @param  mackey       HMAC key
 * @param  mackeylen    HMAC key length
 *
 * @return Session identifier, 0 on error.
 */
//==============================================================================
static u32_t session(u32_t cipher, const u8_t *key, u32_t keylen, u32_t mac, const u8_t *mackey,
        u32_t mackeylen)
{
        struct session_op sess = {
                .cipher = cipher,
                .key = cast(u8_t *, key),
                .keylen = keylen,
                .mac = mac,
                .mackey = cast(u8_t *, mackey),
                .mackeylen = mackeylen,
        };

        return (ioctl(global->fd, CIOCGSESSION, &sess) == 0) ? sess.ses : 0;
}

//==============================================================================
/**
 * @brief  Function releases session.
 *
 * @param  ses          session
 */
//==============================================================================
static void session_end(u32_t ses)
{
        ioctl(global->fd, CIOCFSESSION, &ses);
}

//==============================================================================
/**
 * @brief  Function executes cipher operation.
 *
 * @return true on success.
 */
//==============================================================================
static bool crypt(u32_t ses, u16_t op, u16_t flags, const u8_t *src, u8_t *dst, u32_t len, u8_t *iv)
{
        struct crypt_op cop = {
                .ses = ses,
                .op = op,
                .flags = flags,
                .len = len,
                .src = cast(u8_t *, src),
                .dst = dst,
                .iv = iv,
        };

        return ioctl(global->fd, CIOCCRYPT, &cop) == 0;
}

//==============================================================================
/**
 * @brief  Function executes hash operation.
 *
 * @return true on success.
 */
//==============================================================================
static bool hash(u32_t ses, u16_t flags, const u8_t *src, u32_t len, u8_t *mac)
{
        struct crypt_op cop = {
                .ses = ses,
                .flags = flags,
                .len = len,
                .src = cast(u8_t *, src),
                .mac = mac,
        };

        return ioctl(global->fd, CIOCCRYPT, &cop) == 0;
}

//==============================================================================
/**
 * @brief  Test: session errors.
 */
//==============================================================================
static bool test_sessions(void)
{
        if (session(CRYPTO_AES_CBC, SP_K128, 15, 0, NULL, 0)) {
                return fail("key of 15 bytes accepted");
        }

        if (session(12345, SP_K128, 16, 0, NULL, 0)) {
                return fail("unknown cipher accepted");
        }

        if (session(CRYPTO_AES_CBC, SP_K128, 16, CRYPTO_SHA1, NULL, 0)) {
                return fail("cipher and hash in one session accepted");
        }

        if (session(0, NULL, 0, CRYPTO_SHA2_256_HMAC, NULL, 0)) {
                return fail("HMAC without key accepted");
        }

        u32_t unknown = 0x7FFFFFF0;
        if (ioctl(global->fd, CIOCFSESSION, &unknown) == 0) {
                return fail("unknown session released");
        }

        if (crypt(unknown, COP_ENCRYPT, 0, ECB_PT, global->out, 16, NULL)) {
                return fail("operation of unknown session");
        }

        /* limit of sessions (default 16), released sessions can be created again */
        u32_t ses[20];
        int n = 0;
        while ((n < 20) and (ses[n] = session(CRYPTO_AES_ECB, SP_K128, 16, 0, NULL, 0))) {
                n++;
        }

        bool limit = (n < 20) and (errno == ENOSPC);
        for (int i = 0; i < n; i++) {
                session_end(ses[i]);
        }

        if (not limit) {
                return fail("no limit of sessions");
        }

        u32_t s = session(CRYPTO_AES_ECB, SP_K128, 16, 0, NULL, 0);
        if (not s) {
                return fail("session not created after release");
        }
        session_end(s);

        if (crypt(s, COP_ENCRYPT, 0, ECB_PT, global->out, 16, NULL)) {
                return fail("operation of released session");
        }

        return true;
}

//==============================================================================
/**
 * @brief  Test: AES-ECB (FIPS-197).
 */
//==============================================================================
static bool test_ecb(void)
{
        static const u8_t *const CT[] = {ECB128_CT, ECB192_CT, ECB256_CT};
        u8_t key[32];

        for (int i = 0; i < 32; i++) {
                key[i] = i;
        }

        for (int k = 0; k < 3; k++) {
                u32_t s = session(CRYPTO_AES_ECB, key, 16 + 8 * k, 0, NULL, 0);
                if (not s) {
                        return fail("session");
                }

                bool ok = crypt(s, COP_ENCRYPT, 0, ECB_PT, global->out, 16, NULL) and
                        (memcmp(global->out, CT[k], 16) == 0) and
                        crypt(s, COP_DECRYPT, 0, global->out, global->buf, 16, NULL) and
                        (memcmp(global->buf, ECB_PT, 16) == 0);

                bool partial = crypt(s, COP_ENCRYPT, 0, ECB_PT, global->out, 15, NULL);

                session_end(s);

                if (not ok) {
                        return fail("data mismatch");
                }

                if (partial) {
                        return fail("partial block accepted");
                }
        }

        return true;
}

//==============================================================================
/**
 * @brief  Test: AES-CBC (SP 800-38A), IV of next operation.
 */
//==============================================================================
static bool test_cbc(void)
{
        static const u8_t *const KEY[] = {SP_K128, SP_K256};
        static const u8_t *const CT[] = {CBC128_CT, CBC256_CT};

        for (int k = 0; k < 2; k++) {
                u32_t s = session(CRYPTO_AES_CBC, KEY[k], 16 + 16 * k, 0, NULL, 0);
                if (not s) {
                        return fail("session");
                }

                /* one operation, two operations with IV written back */
                memcpy(global->iv, SP_IV, 16);
                bool ok = crypt(s, COP_ENCRYPT, 0, SP_PT, global->out, 64, global->iv) and
                        (memcmp(global->out, CT[k], 64) == 0) and (memcmp(global->iv, SP_IV, 16) == 0);

                memset(global->out, 0, 64);
                ok = ok and crypt(s, COP_ENCRYPT, COP_FLAG_WRITE_IV, SP_PT, global->out, 32, global->iv) and
                        (memcmp(global->iv, &CT[k][16], 16) == 0) and
                        crypt(s, COP_ENCRYPT, COP_FLAG_WRITE_IV, &SP_PT[32], &global->out[32], 32,
                                global->iv) and
                        (memcmp(global->out, CT[k], 64) == 0);

                /* decryption in place */
                memcpy(global->buf, CT[k], 64);
                memcpy(global->iv, SP_IV, 16);
                ok = ok and
                        crypt(s, COP_DECRYPT, COP_FLAG_WRITE_IV, global->buf, global->buf, 64, global->iv) and
                        (memcmp(global->buf, SP_PT, 64) == 0) and (memcmp(global->iv, &CT[k][48], 16) == 0);

                bool no_iv = crypt(s, COP_ENCRYPT, 0, SP_PT, global->out, 16, NULL);

                session_end(s);

                if (not ok) {
                        return fail("data mismatch");
                }

                if (no_iv) {
                        return fail("operation without IV");
                }
        }

        return true;
}

//==============================================================================
/**
 * @brief  Test: AES-CTR (SP 800-38A), partial block, 128-bit counter.
 */
//==============================================================================
static bool test_ctr(void)
{
        u32_t s = session(CRYPTO_AES_CTR, SP_K128, 16, 0, NULL, 0);
        if (not s) {
                return fail("session");
        }

        memcpy(global->iv, CTR_IV, 16);
        bool ok = crypt(s, COP_ENCRYPT, 0, SP_PT, global->out, 64, global->iv) and
                (memcmp(global->out, CTR128_CT, 64) == 0);

        /* counter with carry over 32 and 64 bits, partial block, next counter */
        memcpy(global->iv, CTR_IV2, 16);
        ok = ok and crypt(s, COP_ENCRYPT, COP_FLAG_WRITE_IV, SP_PT, global->out, 37, global->iv) and
                (memcmp(global->out, CTR128_CT2, 37) == 0) and (memcmp(global->iv, CTR_IV2_NEXT, 16) == 0);

        /* decryption in place */
        memcpy(global->buf, CTR128_CT, 64);
        memcpy(global->iv, CTR_IV, 16);
        ok = ok and crypt(s, COP_DECRYPT, 0, global->buf, global->buf, 64, global->iv) and
                (memcmp(global->buf, SP_PT, 64) == 0);

        session_end(s);

        return ok ? true : fail("data mismatch");
}

//==============================================================================
/**
 * @brief  Function executes GCM operation.
 *
 * @return true on success.
 */
//==============================================================================
static bool gcm(u32_t ses, u16_t op, const u8_t *iv, u32_t iv_len, const u8_t *a, u32_t a_len,
        const u8_t *src, u8_t *dst, u32_t len, u32_t tag_len)
{
        struct crypt_auth_op aop = {
                .ses = ses,
                .op = op,
                .len = len,
                .auth_src = cast(u8_t *, a),
                .auth_len = a_len,
                .src = cast(u8_t *, src),
                .dst = dst,
                .tag_len = tag_len,
                .iv = cast(u8_t *, iv),
                .iv_len = iv_len,
        };

        bool ok = ioctl(global->fd, CIOCAUTHCRYPT, &aop) == 0;

        /* tag in destination */
        if (ok and (op == COP_ENCRYPT) and (aop.tag != &dst[len])) {
                ok = false;
                errno = EFAULT;
        }

        return ok;
}

//==============================================================================
/**
 * @brief  Test: AES-GCM (test cases of GCM specification, other IV length).
 */
//==============================================================================
static bool test_gcm(void)
{
        static const struct {
                const u8_t *k, *iv, *a, *p, *ct;
                u8_t klen, ivlen, alen, plen;
        } TC[] = {
                {GCM2_K, GCM2_IV, GCM2_A, GCM2_P, GCM2_CT, 16, 12, 0, 16},
                {GCM3_K, GCM3_IV, GCM3_A, GCM3_P, GCM3_CT, 16, 12, 0, 64},
                {GCM4_K, GCM4_IV, GCM4_A, GCM4_P, GCM4_CT, 16, 12, 20, 60},
                {GCM6_K, GCM6_IV, GCM6_A, GCM6_P, GCM6_CT, 16, 60, 20, 60},
                {GCM16_K, GCM16_IV, GCM16_A, GCM16_P, GCM16_CT, 32, 12, 20, 60},
                {GCM_FULL_K, GCM_FULL_IV, GCM_FULL_A, GCM_FULL_P, GCM_FULL_CT, 16, 12, 20, 64},
        };

        for (size_t i = 0; i < ARRAY_SIZE(TC); i++) {
                u32_t s = session(CRYPTO_AES_GCM, TC[i].k, TC[i].klen, 0, NULL, 0);
                if (not s) {
                        return fail("session");
                }

                const u32_t len = TC[i].plen;

                /* encryption: cipher text and tag */
                bool ok = gcm(s, COP_ENCRYPT, TC[i].iv, TC[i].ivlen, TC[i].alen ? TC[i].a : NULL, TC[i].alen,
                                  TC[i].p, global->out, len, 0) and
                        (memcmp(global->out, TC[i].ct, len + 16) == 0);

                /* decryption: cipher text with tag */
                memset(global->buf, 0, sizeof(global->buf));
                ok = ok and
                        gcm(s, COP_DECRYPT, TC[i].iv, TC[i].ivlen, TC[i].alen ? TC[i].a : NULL, TC[i].alen,
                                TC[i].ct, global->buf, len + 16, 0) and
                        (memcmp(global->buf, TC[i].p, len) == 0);

                /* tag of 12 bytes */
                ok = ok and
                        gcm(s, COP_ENCRYPT, TC[i].iv, TC[i].ivlen, TC[i].alen ? TC[i].a : NULL, TC[i].alen,
                                TC[i].p, global->out, len, 12) and
                        (memcmp(global->out, TC[i].ct, len + 12) == 0);

                /* changed tag and changed data are rejected */
                memcpy(global->out, TC[i].ct, len + 16);
                global->out[len + 15] ^= 1;
                bool bad_tag = gcm(s, COP_DECRYPT, TC[i].iv, TC[i].ivlen, TC[i].alen ? TC[i].a : NULL,
                        TC[i].alen, global->out, global->buf, len + 16, 0);
                bool bad_tag_err = errno == EACCES;

                global->out[len + 15] ^= 1;
                global->out[0] ^= 0x80;
                bool bad_data = gcm(s, COP_DECRYPT, TC[i].iv, TC[i].ivlen, TC[i].alen ? TC[i].a : NULL,
                        TC[i].alen, global->out, global->buf, len + 16, 0);

                bool via_crypt = crypt(s, COP_ENCRYPT, 0, TC[i].p, global->out, 16, global->iv);

                session_end(s);

                if (not ok) {
                        snprintf(global->error, sizeof(global->error), "test case %u: data mismatch",
                                (uint)i);
                        return false;
                }

                if (bad_tag or not bad_tag_err or bad_data) {
                        snprintf(global->error, sizeof(global->error),
                                "test case %u: changed message accepted", (uint)i);
                        return false;
                }

                if (via_crypt) {
                        return fail("GCM by CIOCCRYPT accepted");
                }
        }

        return true;
}

//==============================================================================
/**
 * @brief  Test: SHA-1 and SHA-256, one part and multi-part data.
 */
//==============================================================================
static bool test_hash(void)
{
        static const struct {
                u32_t mac;
                u8_t size;
                const u8_t *abc, *empty, *lng;
        } H[] = {
                {CRYPTO_SHA1, 20, SHA1_ABC, SHA1_EMPTY, SHA1_LONG},
                {CRYPTO_SHA2_256, 32, SHA256_ABC, SHA256_EMPTY, SHA256_LONG},
        };

        for (size_t i = 0; i < ARRAY_SIZE(H); i++) {
                u32_t s = session(0, NULL, 0, H[i].mac, NULL, 0);
                if (not s) {
                        return fail("session");
                }

                const size_t n = H[i].size;
                bool ok = hash(s, 0, cast(const u8_t *, "abc"), 3, global->out) and
                        (memcmp(global->out, H[i].abc, n) == 0);
                ok = ok and hash(s, 0, NULL, 0, global->out) and (memcmp(global->out, H[i].empty, n) == 0);
                ok = ok and hash(s, 0, global->msg, LONG_LEN, global->out) and
                        (memcmp(global->out, H[i].lng, n) == 0);

                /* multi-part: parts not aligned to blocks, reset of started hash */
                ok = ok and hash(s, COP_FLAG_UPDATE, cast(const u8_t *, "xyz"), 3, NULL);
                ok = ok and hash(s, COP_FLAG_UPDATE | COP_FLAG_RESET, global->msg, 100, NULL);
                ok = ok and hash(s, COP_FLAG_UPDATE, &global->msg[100], 333, NULL);
                ok = ok and hash(s, COP_FLAG_FINAL, &global->msg[433], LONG_LEN - 433, global->out) and
                        (memcmp(global->out, H[i].lng, n) == 0);

                /* one part after multi-part */
                ok = ok and hash(s, 0, cast(const u8_t *, "abc"), 3, global->out) and
                        (memcmp(global->out, H[i].abc, n) == 0);

                session_end(s);

                if (not ok) {
                        return fail("digest mismatch");
                }
        }

        return true;
}

//==============================================================================
/**
 * @brief  Test: HMAC (RFC 2202, RFC 4231), long key, multi-part data.
 */
//==============================================================================
static bool test_hmac(void)
{
        u8_t key[131];

        memset(key, 0x0B, 20);
        u32_t s = session(0, NULL, 0, CRYPTO_SHA1_HMAC, key, 20);
        bool ok = s and hash(s, 0, cast(const u8_t *, "Hi There"), 8, global->out) and
                (memcmp(global->out, HMAC1_1, 20) == 0);
        session_end(s);

        s = session(0, NULL, 0, CRYPTO_SHA2_256_HMAC, key, 20);
        ok = ok and s and hash(s, 0, cast(const u8_t *, "Hi There"), 8, global->out) and
                (memcmp(global->out, HMAC256_1, 32) == 0);
        session_end(s);

        memset(key, 0xAA, sizeof(key));
        const char *m6 = "Test Using Larger Than Block-Size Key - Hash Key First";
        s = session(0, NULL, 0, CRYPTO_SHA2_256_HMAC, key, sizeof(key));
        ok = ok and s and hash(s, 0, cast(const u8_t *, m6), strlen(m6), global->out) and
                (memcmp(global->out, HMAC256_6, 32) == 0);
        session_end(s);

        s = session(0, NULL, 0, CRYPTO_SHA2_256_HMAC, cast(const u8_t *, "dnx-key"), 7);
        ok = ok and s and hash(s, COP_FLAG_UPDATE, global->msg, 500, NULL) and
                hash(s, COP_FLAG_FINAL, &global->msg[500], LONG_LEN - 500, global->out) and
                (memcmp(global->out, HMAC256_LONG, 32) == 0);
        ok = ok and hash(s, 0, global->msg, LONG_LEN, global->out) and
                (memcmp(global->out, HMAC256_LONG, 32) == 0);
        session_end(s);

        return ok ? true : fail("MAC mismatch");
}

//==============================================================================
/**
 * @brief  Test: session information (names of algorithm and implementation).
 */
//==============================================================================
static bool test_info(void)
{
        struct session_info_op info;

        u32_t s = session(CRYPTO_AES_CBC, SP_K128, 16, 0, NULL, 0);
        memset(&info, 0, sizeof(info));
        info.ses = s;
        bool ok = s and (ioctl(global->fd, CIOCGSESSINFO, &info) == 0) and
                isstreq(info.cipher_info.cra_name, "cbc(aes)") and
                (strncmp(info.cipher_info.cra_driver_name, "cbc(aes)-", 9) == 0);
        session_end(s);

        if (ok) {
                printf("(%s", info.cipher_info.cra_driver_name);
        }

        s = session(0, NULL, 0, CRYPTO_SHA2_256_HMAC, SP_K128, 16);
        memset(&info, 0, sizeof(info));
        info.ses = s;
        ok = ok and s and (ioctl(global->fd, CIOCGSESSINFO, &info) == 0) and
                isstreq(info.hash_info.cra_name, "hmac(sha256)");
        session_end(s);

        if (ok) {
                printf(", %s) ", info.hash_info.cra_driver_name);
        }

        u32_t feat = 1;
        ok = ok and (ioctl(global->fd, CIOCASYMFEAT, &feat) == 0) and (feat == 0);

        return ok ? true : fail("information not valid");
}

//==============================================================================
/**
 * @brief  Function executes test.
 *
 * @param  name         name
 * @param  fn           test function
 */
//==============================================================================
static void test(const char *name, test_fn_t fn)
{
        global->executed++;
        global->error[0] = '\0';
        printf("TEST %2d: %s... ", global->executed, name);
        fflush(stdout);

        if (fn()) {
                global->passed++;
                puts("[SUCCESS]");
        } else {
                global->failed++;
                puts("[FAILURE]");
                printf("=> %s\n", global->error);
        }
}

//==============================================================================
/**
 * @brief  Function measures speed of operation on buffer.
 *
 * @param  name         name
 * @param  cipher       cipher (0: hash)
 * @param  keylen       key length
 * @param  mac          hash
 * @param  buf          buffer (BENCH_SIZE)
 */
//==============================================================================
static void bench(const char *name, u32_t cipher, u32_t keylen, u32_t mac, u8_t *buf)
{
        u32_t s = session(cipher, SP_K256, keylen, mac, NULL, 0);
        if (not s) {
                printf("%-14s session error (%d)\n", name, errno);
                return;
        }

        struct session_info_op info;
        memset(&info, 0, sizeof(info));
        info.ses = s;
        ioctl(global->fd, CIOCGSESSINFO, &info);

        u32_t bytes = 0;
        u32_t t0 = get_uptime_ms();
        u32_t ms = 0;
        bool ok = true;

        while (ok and (ms < BENCH_MS)) {
                if (cipher == CRYPTO_AES_GCM) {
                        ok = gcm(s, COP_ENCRYPT, global->iv, 12, NULL, 0, buf, buf, BENCH_SIZE - 16, 0);
                } else if (cipher) {
                        ok = crypt(s, COP_ENCRYPT, 0, buf, buf, BENCH_SIZE, global->iv);
                } else {
                        ok = hash(s, 0, buf, BENCH_SIZE, global->out);
                }

                bytes += BENCH_SIZE;
                ms = get_uptime_ms() - t0;
        }

        session_end(s);

        const char *drv = cipher ? info.cipher_info.cra_driver_name : info.hash_info.cra_driver_name;
        printf("%-14s %8lu KiB/s  %s\n", name,
                ok ? cast(unsigned long, (cast(u64_t, bytes) * 1000) / (ms * 1024)) : 0, drv);
}

//==============================================================================
/**
 * @brief  Program main function.
 *
 * @param  argc         count of arguments
 * @param  argv         argument table
 *
 * @return Exit code.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        bool benchmark = (argc > 1) and isstreq(argv[1], "-b");

        if ((argc > 1) and not benchmark) {
                printf("Usage: %s [-b]\n", argv[0]);
                puts("Test of /dev/crypto (known answers), -b: speed of 4 KiB operations.");
                return EXIT_FAILURE;
        }

        global->fd = open(DEV, O_RDWR);
        if (global->fd < 0) {
                perror(DEV);
                return EXIT_FAILURE;
        }

        for (int i = 0; i < LONG_LEN; i++) {
                global->msg[i] = i * 7 + 3;
        }

        if (benchmark) {
                u8_t *buf = calloc(1, BENCH_SIZE);
                if (buf) {
                        bench("aes-128-cbc", CRYPTO_AES_CBC, 16, 0, buf);
                        bench("aes-256-cbc", CRYPTO_AES_CBC, 32, 0, buf);
                        bench("aes-128-ctr", CRYPTO_AES_CTR, 16, 0, buf);
                        bench("aes-128-gcm", CRYPTO_AES_GCM, 16, 0, buf);
                        bench("sha1", 0, 0, CRYPTO_SHA1, buf);
                        bench("sha256", 0, 0, CRYPTO_SHA2_256, buf);
                        free(buf);
                }

                close(global->fd);
                return EXIT_SUCCESS;
        }

        test("Sessions: errors, limit, release", test_sessions);
        test("AES-ECB (FIPS-197)", test_ecb);
        test("AES-CBC (SP 800-38A), IV", test_cbc);
        test("AES-CTR (SP 800-38A), 128-bit counter", test_ctr);
        test("AES-GCM (test cases, tag check)", test_gcm);
        test("SHA-1, SHA-256 (one and many parts)", test_hash);
        test("HMAC (RFC 2202, RFC 4231)", test_hmac);
        test("Session information", test_info);

        close(global->fd);

        printf("\nSUMMARY: executed: %d, passed: %d, failed: %d, skipped: 0\n", global->executed,
                global->passed, global->failed);

        return global->failed ? EXIT_FAILURE : EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
