/* Host test of the tuya library: OpenSSL crypto backend and BSD sockets.
 * Usage: tuya_host_test <ip> <port> <3.3|3.4> <device id> <local key> [on|off|status]
 * Build: gcc -I host -funsigned-char -o tuya_host_test tuya_host_test.c ../tuya.c -lcrypto
 * Not part of the dnx build. */
#include <stdio.h>
#include <iso646.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include "../tuya.h"

static int io_write(void *ctx, const void *buf, size_t len)
{
        return (int)send(*(int *)ctx, buf, len, 0);
}

static int io_read(void *ctx, void *buf, size_t len)
{
        return (int)recv(*(int *)ctx, buf, len, 0);
}

static int aes_ecb(void *ctx, const uint8_t *key, const uint8_t *in, uint8_t *out, size_t len, bool enc)
{
        (void)ctx;
        EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
        int n = 0, m = 0, ok = 0;
        if (c and EVP_CipherInit_ex(c, EVP_aes_128_ecb(), NULL, key, NULL, enc ? 1 : 0)) {
                EVP_CIPHER_CTX_set_padding(c, 0);
                ok = EVP_CipherUpdate(c, out, &n, in, (int)len) and EVP_CipherFinal_ex(c, out + n, &m);
        }
        EVP_CIPHER_CTX_free(c);
        return ok ? 0 : -1;
}

static int hmac_sha256(void *ctx, const uint8_t *key, size_t klen, const uint8_t *data, size_t len, uint8_t *out)
{
        (void)ctx;
        unsigned n = 32;
        return HMAC(EVP_sha256(), key, (int)klen, data, len, out, &n) ? 0 : -1;
}

static int rnd(void *ctx, uint8_t *buf, size_t len)
{
        (void)ctx;
        return RAND_bytes(buf, (int)len) == 1 ? 0 : -1;
}

#define CHECK(x) do { int e_ = (x); if (e_ != TUYA_OK) { printf("FAIL %s -> %d\n", #x, e_); return 1; } } while (0)
#define EXPECT(c) do { if (not (c)) { printf("FAIL %s\n", #c); return 1; } } while (0)

int main(int argc, char **argv)
{
        if (argc < 6) {
                fprintf(stderr, "usage: %s ip port ver id key [on|off|status]\n", argv[0]);
                return 2;
        }

        int s = socket(AF_INET, SOCK_STREAM, 0);
        struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)atoi(argv[2]))};
        inet_pton(AF_INET, argv[1], &a.sin_addr);
        struct timeval tv = {.tv_sec = 3};
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        if (connect(s, (struct sockaddr *)&a, sizeof(a)) != 0) {
                perror("connect");
                return 1;
        }

        tuya_io_t io = {io_write, io_read, &s};
        tuya_crypto_t cr = {aes_ecb, hmac_sha256, rnd, NULL};
        tuya_t *t = malloc(sizeof(*t));
        int ver = (strcmp(argv[3], "3.4") == 0) ? TUYA_VERSION_34 : TUYA_VERSION_33;
        CHECK(tuya_init(t, &io, &cr, argv[4], argv[5], ver));
        CHECK(tuya_open(t));

        char json[TUYA_JSON_MAX];
        bool v;

        if (argc >= 7) {
                if (strcmp(argv[6], "on") == 0) {
                        CHECK(tuya_set_bool(t, 1, true));
                } else if (strcmp(argv[6], "off") == 0) {
                        CHECK(tuya_set_bool(t, 1, false));
                }
                CHECK(tuya_get_status(t, json, sizeof(json)));
                printf("%s\n", json);
                return 0;
        }

        CHECK(tuya_get_status(t, json, sizeof(json)));
        printf("status0 %s\n", json);
        EXPECT(tuya_json_get_bool(json, 1, &v) and not v);

        CHECK(tuya_set_bool(t, 1, true));
        CHECK(tuya_get_status(t, json, sizeof(json)));
        printf("status1 %s\n", json);
        EXPECT(tuya_json_get_bool(json, 1, &v) and v);

        CHECK(tuya_set_bool(t, 1, false));
        CHECK(tuya_get_status(t, json, sizeof(json)));
        printf("status2 %s\n", json);
        EXPECT(tuya_json_get_bool(json, 1, &v) and not v);

        printf("PASS\n");
        close(s);
        free(t);
        return 0;
}
