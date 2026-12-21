/*==============================================================================
File    fwcrypt.c

Author  Daniel Zorychta

Brief   Verify and decrypt encrypted and signed firmware files (tools/fwcrypt.py).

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
#include <errno.h>
#include <dnx/misc.h>
#include <fwcrypt.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/

/*==============================================================================
  Local types, enums definitions
==============================================================================*/

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        uint8_t aes_key[FWCRYPT_AES_KEY_SIZE];
        uint8_t pub_key[FWCRYPT_PUBLIC_KEY_SIZE];
        fwcrypt_info_t info;
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(fwcrypt, STACK_DEPTH_LARGE);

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
        printf("Usage: %s info FILE\n", name);
        printf("       %s verify -p PUBKEY FILE\n", name);
        printf("       %s decrypt -p PUBKEY -k AESKEY FILE OUTPUT\n", name);
        printf("Verify and decrypt firmware files created by tools/fwcrypt.py.\n");
        printf("  -p PUBKEY  Ed25519 public key, 32 bytes (fwcrypt.py export --pub-bin)\n");
        printf("  -k AESKEY  AES-256 key, 32 bytes (fwcrypt.py export --aes-bin)\n");
}

//==============================================================================
/**
 * @brief  Read key file (exactly size bytes).
 *
 * @param  path         file
 * @param  key          key buffer
 * @param  size         key size
 *
 * @return true on success.
 */
//==============================================================================
static bool read_key(const char *path, uint8_t *key, size_t size)
{
        FILE *f = fopen(path, "r");
        if (not f) {
                perror(path);
                return false;
        }

        uint8_t extra;
        bool ok = (fread(key, 1, size, f) == size) and (fread(&extra, 1, 1, f) == 0);
        fclose(f);

        if (not ok) {
                fprintf(stderr, "%s: key must have %u bytes\n", path, (unsigned)size);
        }

        return ok;
}

//==============================================================================
/**
 * @brief  Print hexadecimal data.
 */
//==============================================================================
static void print_hex(const char *name, const uint8_t *data, size_t len)
{
        printf("%-12s", name);

        for (size_t i = 0; i < len; i++) {
                printf("%02x", data[i]);
        }

        printf("\n");
}

//==============================================================================
/**
 * @brief  Print information of file.
 */
//==============================================================================
static void print_info(const fwcrypt_info_t *info)
{
        printf("format      %u\n", info->format);
        printf("cipher      %s\n", (info->cipher == FWCRYPT_CIPHER_AES_256_CTR) ? "AES-256-CTR" : "?");
        printf("signature   %s\n",
                (info->signature == FWCRYPT_SIGNATURE_ED25519_SHA256) ? "Ed25519 (SHA-256)" : "?");
        printf("size        %lu\n", (unsigned long)info->size);
        printf("fw version  0x%08lx\n", (unsigned long)info->fw_version);
        printf("flags       0x%08lx\n", (unsigned long)info->flags);
        print_hex("aes key id", info->aes_key_id, FWCRYPT_KEY_ID_SIZE);
        print_hex("sign key id", info->sign_key_id, FWCRYPT_KEY_ID_SIZE);
}

//==============================================================================
/**
 * @brief  Main function.
 *
 * @param  argc         count of arguments
 * @param  argv         arguments
 *
 * @return Exit status: 0 on success, 1 on error, 2 on wrong arguments.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        if (argc < 3) {
                print_help(argv[0]);
                return 2;
        }

        const char *cmd = argv[1];
        const char *pub = NULL;
        const char *aes = NULL;
        const char *files[2] = {NULL, NULL};
        int nfiles = 0;

        for (int i = 2; i < argc; i++) {
                if (isstreq(argv[i], "-p") and (i + 1 < argc)) {
                        pub = argv[++i];
                } else if (isstreq(argv[i], "-k") and (i + 1 < argc)) {
                        aes = argv[++i];
                } else if ((argv[i][0] != '-') and (nfiles < 2)) {
                        files[nfiles++] = argv[i];
                } else {
                        print_help(argv[0]);
                        return 2;
                }
        }

        int err;

        if (isstreq(cmd, "info") and (nfiles == 1)) {
                err = fwcrypt_read_info(files[0], &global->info);
                if (not err) {
                        print_info(&global->info);
                }

        } else if (isstreq(cmd, "verify") and pub and (nfiles == 1)) {
                if (not read_key(pub, global->pub_key, sizeof(global->pub_key))) {
                        return 1;
                }

                fwcrypt_t *ctx = fwcrypt_new(NULL, global->pub_key);
                err = ctx ? fwcrypt_verify(ctx, files[0], &global->info) : errno;
                fwcrypt_delete(ctx);

        } else if (isstreq(cmd, "decrypt") and pub and aes and (nfiles == 2)) {
                if (not read_key(pub, global->pub_key, sizeof(global->pub_key)) or
                        not read_key(aes, global->aes_key, sizeof(global->aes_key))) {
                        memset(global->aes_key, 0, sizeof(global->aes_key));
                        return 1;
                }

                fwcrypt_t *ctx = fwcrypt_new(global->aes_key, global->pub_key);
                memset(global->aes_key, 0, sizeof(global->aes_key));
                err = ctx ? fwcrypt_decrypt_to_file(ctx, files[0], files[1], &global->info) : errno;
                fwcrypt_delete(ctx);

        } else {
                print_help(argv[0]);
                return 2;
        }

        if (err) {
                const char *msg = (err == EACCES) ? "signature not valid"
                        : (err == EPERM)          ? "other AES key"
                        : (err == EINVAL)         ? "not a firmware file or unsupported format"
                                                  : strerror(err);
                fprintf(stderr, "%s: %s\n", files[0], msg);
                return 1;
        }

        if (not isstreq(cmd, "info")) {
                printf("%s: OK (%lu bytes, fw version 0x%08lx)\n", files[0], (unsigned long)global->info.size,
                        (unsigned long)global->info.fw_version);
        }

        return 0;
}

/*==============================================================================
  End of file
==============================================================================*/
