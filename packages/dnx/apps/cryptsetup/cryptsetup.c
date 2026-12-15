/*==============================================================================
File    cryptsetup.c

Author  Daniel Zorychta

Brief   Management of encrypted volumes (LUKS1) of the CRYPT driver,
        compatible with Linux cryptsetup.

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
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/mount.h>
#include <dnx/misc.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define MAPPER_DIR  "/dev/mapper"
#define MAX_KEY     8192 /* CRYPT driver limit */
#define MAX_TTY_KEY 512
#define PATH_LEN    96
#define CONFIG_LEN  160

/* exit codes of cryptsetup */
#define EXIT_PARAMS 1
#define EXIT_PERM   2
#define EXIT_NOMEM  3
#define EXIT_DEVICE 4
#define EXIT_BUSY   5

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
typedef struct {
        char *data;
        size_t len;
} passkey_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        const char *cipher;
        const char *hash;
        const char *key_file;
        u16_t key_size;
        u32_t iter_time;
        u32_t iterations;
        u32_t align;
        u32_t wrbuf;
        int slot;
        bool batch;
        char node[PATH_LEN];
        char config[CONFIG_LEN];
        passkey_t key;
        passkey_t new_key;
        CRYPT_info_t info;
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(cryptsetup, STACK_DEPTH_MEDIUM);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  Print usage.
 *
 * @param  name         program name
 */
//==============================================================================
static void usage(const char *name)
{
        printf("Usage: %s [options] <action> <arguments>\n", name);
        puts("Encrypted volumes LUKS1 (CRYPT driver), compatible with Linux cryptsetup.");
        puts("Actions:");
        puts("  luksFormat <device>             format device (all data are lost)");
        puts("  open <device> <name>            open volume as " MAPPER_DIR "/<name> (luksOpen)");
        puts("  close <name>                    close volume (luksClose)");
        puts("  status <name>                   state of volume");
        puts("  luksDump <device>               header of volume");
        puts("  luksAddKey <device> [<file>]    add passphrase (new key from file)");
        puts("  luksKillSlot <device> <slot>    destroy key slot");
        puts("  isLuks <device>                 exit status 0 if device is LUKS1 volume");
        puts("  benchmark                       speed of PBKDF2 and cipher (memory only)");
        puts("Options:");
        puts("  -c, --cipher <spec>             cipher (aes-xts-plain64, aes-cbc-essiv:sha256, ...)");
        puts("  -s, --key-size <bits>           volume key size (XTS: 512, 256; CBC: 256, 192, 128)");
        puts("  -h, --hash <name>               hash of PBKDF2 (sha256, sha1)");
        puts("  -i, --iter-time <ms>            unlocking time of new key slot (default 1000)");
        puts("      --pbkdf-force-iterations <n> PBKDF2 iterations of new key slot (min. 1000)");
        puts("      --align-payload <sectors>   alignment of data (default 2048)");
        puts("  -d, --key-file <file>           passphrase from file ('-': standard input)");
        puts("  -S, --key-slot <n>              key slot 0..7");
        puts("      --wrbuf <bytes>             write buffer of open volume (default 4096)");
        puts("  -q, --batch-mode                do not ask for confirmation");
        puts("      --type luks1                type of volume (only LUKS1)");
        puts("Passphrase is read from terminal (twice for new key) or one line of other input.");
}

//==============================================================================
/**
 * @brief  Wipe memory.
 *
 * @param  mem          memory
 * @param  len          size
 */
//==============================================================================
static void wipe(void *mem, size_t len)
{
        volatile char *p = mem;
        while (len--) {
                *p++ = 0;
        }
}

//==============================================================================
/**
 * @brief  Release key.
 *
 * @param  key          key
 */
//==============================================================================
static void key_free(passkey_t *key)
{
        if (key->data) {
                wipe(key->data, key->len);
                free(key->data);
        }

        key->data = NULL;
        key->len = 0;
}

//==============================================================================
/**
 * @brief  Function returns exit code of error.
 *
 * @param  err          errno value
 *
 * @return Exit code.
 */
//==============================================================================
static int exit_code(int err)
{
        switch (err) {
        case EACCES:
        case EPERM:
                return EXIT_PERM;
        case ENOMEM:
                return EXIT_NOMEM;
        case ENOENT:
        case ENODEV:
        case ENXIO:
        case EMEDIUMTYPE:
                return EXIT_DEVICE;
        case EBUSY:
                return EXIT_BUSY;
        default:
                return EXIT_PARAMS;
        }
}

//==============================================================================
/**
 * @brief  Print error and return exit code.
 *
 * @param  what         operation or object
 *
 * @return Exit code.
 */
//==============================================================================
static int error(const char *what)
{
        int err = errno;

        if (err == EACCES) {
                puts("No key available with this passphrase.");
        } else if (err == EMEDIUMTYPE) {
                printf("Device %s is not a valid LUKS1 device.\n", what);
        } else {
                printf("%s: %s\n", what, strerror(err));
        }

        return exit_code(err);
}

//==============================================================================
/**
 * @brief  Read key from file (whole file, '-': standard input).
 *
 * @param  path         file
 * @param  key          key
 *
 * @return true on success.
 */
//==============================================================================
static bool read_key_file(const char *path, passkey_t *key)
{
        FILE *f = isstreq(path, "-") ? stdin : fopen(path, "r");
        if (not f) {
                perror(path);
                return false;
        }

        key->data = malloc(MAX_KEY + 1);
        if (key->data) {
                key->len = fread(key->data, 1, MAX_KEY + 1, f);
        }

        if (f != stdin) {
                fclose(f);
        }

        if (not key->data) {
                puts("Out of memory.");
                return false;
        }

        if ((key->len == 0) or (key->len > MAX_KEY)) {
                printf("Key file %s is empty or too long (max %d bytes).\n", path, MAX_KEY);
                key_free(key);
                return false;
        }

        return true;
}

//==============================================================================
/**
 * @brief  Read passphrase from terminal (echo off, optionally verified) or one
 *         line of other input.
 *
 * @param  prompt       prompt
 * @param  verify       read twice from terminal
 * @param  key          key
 *
 * @return true on success.
 */
//==============================================================================
static bool read_passphrase(const char *prompt, bool verify, passkey_t *key)
{
        bool tty = ioctl(fileno(stdin), IOCTL_TTY__ECHO_OFF) == 0;
        char *repeat = NULL;
        bool ok = false;

        key->data = malloc(MAX_TTY_KEY + 2);
        if (verify and tty) {
                repeat = malloc(MAX_TTY_KEY + 2);
        }

        if (key->data and (repeat or not(verify and tty))) {
                if (tty) {
                        printf("%s", prompt);
                        fflush(stdout);
                }

                ok = fgets(key->data, MAX_TTY_KEY + 2, stdin) != NULL;
                if (tty) {
                        puts("");
                }

                if (ok and repeat) {
                        printf("Verify passphrase: ");
                        fflush(stdout);
                        ok = fgets(repeat, MAX_TTY_KEY + 2, stdin) != NULL;
                        puts("");

                        if (ok and not isstreq(key->data, repeat)) {
                                puts("Passphrases do not match.");
                                ok = false;
                        }
                }

                if (ok) {
                        key->data[strcspn(key->data, "\r\n")] = '\0';
                        key->len = strlen(key->data);

                        if (key->len == 0) {
                                puts("No passphrase entered.");
                                ok = false;
                        }
                }
        } else {
                puts("Out of memory.");
        }

        if (tty) {
                ioctl(fileno(stdin), IOCTL_TTY__ECHO_ON);
        }

        if (repeat) {
                wipe(repeat, MAX_TTY_KEY + 2);
                free(repeat);
        }

        if (key->data) {
                key->len = ok ? key->len : (MAX_TTY_KEY + 2);
                if (not ok) {
                        key_free(key);
                }
        }

        return ok;
}

//==============================================================================
/**
 * @brief  Get passphrase: key file (option -d) or terminal.
 *
 * @param  prompt       prompt
 * @param  verify       read twice from terminal
 *
 * @return true on success.
 */
//==============================================================================
static bool get_key(const char *prompt, bool verify)
{
        if (global->key_file) {
                return read_key_file(global->key_file, &global->key);
        } else {
                return read_passphrase(prompt, verify, &global->key);
        }
}

//==============================================================================
/**
 * @brief  Ask for confirmation (unless batch mode).
 *
 * @param  text         warning
 *
 * @return true when confirmed.
 */
//==============================================================================
static bool confirm(const char *text)
{
        if (global->batch) {
                return true;
        }

        printf("\nWARNING!\n========\n%s\n\nAre you sure? (Type 'yes' in capital letters): ", text);
        fflush(stdout);

        char answer[8];
        if (fgets(answer, sizeof(answer), stdin) and (strncmp(answer, "YES", 3) == 0)) {
                return true;
        }

        puts("Operation aborted.");
        return false;
}

//==============================================================================
/**
 * @brief  Node path of volume name (name: node in mapper directory, path: as is).
 *
 * @param  name         name or path
 */
//==============================================================================
static void set_node(const char *name)
{
        if (name[0] == '/') {
                snprintf(global->node, sizeof(global->node), "%s", name);
        } else {
                snprintf(global->node, sizeof(global->node), "%s/%s", MAPPER_DIR, name);
        }
}

//==============================================================================
/**
 * @brief  Create CRYPT driver instance of device (node global->node).
 *
 * @param  device       encrypted device (NULL: instance without device)
 *
 * @return On success 0, otherwise -1 (errno set).
 */
//==============================================================================
static int attach(const char *device)
{
        struct stat st;
        if (device and (stat(device, &st) != 0)) {
                return -1;
        }

        mkdir(MAPPER_DIR, 0755);

        if (device) {
                int n = snprintf(global->config, sizeof(global->config), "path=%s", device);
                if (global->wrbuf) {
                        snprintf(&global->config[n], sizeof(global->config) - n, ",wrbuf=%u",
                                cast(uint, global->wrbuf));
                }
        }

        for (int major = 0; major < 256; major++) {
                if (driver_init("CRYPT", major, 0, global->node, device ? global->config : NULL) == 0) {
                        return 0;
                }

                if (errno != EADDRINUSE) {
                        return -1;
                }
        }

        errno = ENOSPC;
        return -1;
}

//==============================================================================
/**
 * @brief  Release CRYPT driver instance and its node.
 *
 * @return On success 0, otherwise -1 (errno set).
 */
//==============================================================================
static int detach(void)
{
        int r = driver_release2(global->node);
        if (r == 0) {
                remove(global->node);
        }
        return r;
}

//==============================================================================
/**
 * @brief  Execute request on device by temporary driver instance.
 *
 * @param  device       encrypted device (NULL: instance without device)
 * @param  request      ioctl request
 * @param  arg          argument
 *
 * @return On success 0, otherwise -1 (errno set).
 */
//==============================================================================
static int device_request(const char *device, int request, void *arg)
{
        snprintf(global->node, sizeof(global->node), "%s/.cryptsetup%u", MAPPER_DIR, cast(uint, getpid()));

        if (attach(device) != 0) {
                return -1;
        }

        int r = -1;
        int fd = open(global->node, O_RDWR);
        if (fd >= 0) {
                r = ioctl(fd, request, arg);
                close(fd);
        }

        int err = errno;
        detach();
        errno = err;

        return r;
}

//==============================================================================
/**
 * @brief  Execute request on node of open volume.
 *
 * @param  request      ioctl request
 * @param  arg          argument
 *
 * @return On success 0, otherwise -1 (errno set).
 */
//==============================================================================
static int node_request(int request, void *arg)
{
        int r = -1;
        int fd = open(global->node, O_RDWR);
        if (fd >= 0) {
                r = ioctl(fd, request, arg);
                int err = errno;
                close(fd);
                errno = err;
        }
        return r;
}

//==============================================================================
/**
 * @brief  Action luksFormat.
 */
//==============================================================================
static int luks_format(const char *device)
{
        char text[PATH_LEN + 64];
        snprintf(text, sizeof(text), "This will overwrite data on %s irrevocably.", device);
        if (not confirm(text)) {
                return EXIT_PARAMS;
        }

        char prompt[PATH_LEN + 32];
        snprintf(prompt, sizeof(prompt), "Enter passphrase for %s: ", device);
        if (not get_key(prompt, true)) {
                return EXIT_PARAMS;
        }

        CRYPT_format_t fmt = {
                .key = global->key.data,
                .key_len = global->key.len,
                .cipher = global->cipher,
                .key_size = global->key_size,
                .hash = global->hash,
                .iterations = global->iterations,
                .iter_time = global->iter_time,
                .align = global->align,
        };

        if (device_request(device, IOCTL_CRYPT__FORMAT, &fmt) != 0) {
                return error(device);
        }

        puts("Key slot 0 created.");
        return EXIT_SUCCESS;
}

//==============================================================================
/**
 * @brief  Action open.
 */
//==============================================================================
static int luks_open(const char *device, const char *name)
{
        set_node(name);

        struct stat st;
        if (stat(global->node, &st) == 0) {
                printf("Device %s already exists.\n", global->node);
                return EXIT_BUSY;
        }

        char prompt[PATH_LEN + 32];
        snprintf(prompt, sizeof(prompt), "Enter passphrase for %s: ", device);
        if (not get_key(prompt, false)) {
                return EXIT_PARAMS;
        }

        if (attach(device) != 0) {
                return error(device);
        }

        CRYPT_key_t key = {.key = global->key.data, .key_len = global->key.len, .slot = global->slot};

        if (node_request(IOCTL_CRYPT__OPEN, &key) != 0) {
                int err = errno;
                detach();
                errno = err;
                return error(device);
        }

        return EXIT_SUCCESS;
}

//==============================================================================
/**
 * @brief  Action close.
 */
//==============================================================================
static int luks_close(const char *name)
{
        set_node(name);

        if (node_request(IOCTL_CRYPT__CLOSE, NULL) != 0) {
                if (errno == EBUSY) {
                        printf("Device %s is still in use.\n", global->node);
                        return EXIT_BUSY;
                }
                return error(global->node);
        }

        if (detach() != 0) {
                return error(global->node);
        }

        return EXIT_SUCCESS;
}

//==============================================================================
/**
 * @brief  Action status.
 */
//==============================================================================
static int luks_status(const char *name)
{
        set_node(name);

        CRYPT_info_t *info = &global->info;
        if (node_request(IOCTL_CRYPT__GET_INFO, info) != 0) {
                if (errno == ENOENT) {
                        printf("%s is inactive.\n", global->node);
                        return EXIT_DEVICE;
                }
                return error(global->node);
        }

        printf("%s is %s.\n", global->node, info->open ? "active" : "inactive");
        printf("  type:     %s\n", info->luks ? "LUKS1" : "n/a");
        if (info->luks) {
                printf("  cipher:   %s\n", info->cipher);
                printf("  keysize:  %u bits\n", info->key_size);
        }
        printf("  device:   %s\n", info->path);
        if (info->luks) {
                printf("  offset:   %lu sectors\n", cast(unsigned long, info->payload_offset));
        }
        if (info->open) {
                printf("  size:     %lu sectors\n", cast(unsigned long, info->size / 512));
                printf("  key slot: %d\n", info->slot);
        }
        printf("  wrbuf:    %lu bytes\n", cast(unsigned long, info->wrbuf));

        return info->open ? EXIT_SUCCESS : EXIT_DEVICE;
}

//==============================================================================
/**
 * @brief  Action luksDump.
 */
//==============================================================================
static int luks_dump(const char *device)
{
        CRYPT_info_t *info = &global->info;
        if (device_request(device, IOCTL_CRYPT__GET_INFO, info) != 0) {
                return error(device);
        }

        if (not info->luks) {
                errno = EMEDIUMTYPE;
                return error(device);
        }

        char *mode = strchr(info->cipher, '-');
        if (mode) {
                *mode++ = '\0';
        }

        printf("LUKS header information for %s\n\n", device);
        printf("Version:        1\n");
        printf("Cipher name:    %s\n", info->cipher);
        printf("Cipher mode:    %s\n", mode ? mode : "");
        printf("Hash spec:      %s\n", info->hash);
        printf("Payload offset: %lu\n", cast(unsigned long, info->payload_offset));
        printf("MK bits:        %u\n", info->key_size);
        printf("MK iterations:  %lu\n", cast(unsigned long, info->mk_iterations));
        printf("UUID:           %s\n", info->uuid);
        if (not info->supported) {
                puts("(cipher or hash is not supported by dnx)");
        }
        puts("");

        for (int i = 0; i < CRYPT_SLOTS; i++) {
                if (info->slot_iterations[i]) {
                        printf("Key Slot %d: ENABLED\n\tIterations:\t%lu\n", i,
                                cast(unsigned long, info->slot_iterations[i]));
                } else {
                        printf("Key Slot %d: DISABLED\n", i);
                }
        }

        return EXIT_SUCCESS;
}

//==============================================================================
/**
 * @brief  Action luksAddKey.
 */
//==============================================================================
static int luks_add_key(const char *device, const char *new_key_file)
{
        if (not get_key("Enter any existing passphrase: ", false)) {
                return EXIT_PARAMS;
        }

        bool ok = new_key_file
                ? read_key_file(new_key_file, &global->new_key)
                : read_passphrase("Enter new passphrase for key slot: ", true, &global->new_key);
        if (not ok) {
                return EXIT_PARAMS;
        }

        CRYPT_add_key_t add = {
                .key = global->key.data,
                .key_len = global->key.len,
                .new_key = global->new_key.data,
                .new_key_len = global->new_key.len,
                .slot = global->slot,
                .iterations = global->iterations,
                .iter_time = global->iter_time,
        };

        if (device_request(device, IOCTL_CRYPT__ADD_KEY, &add) != 0) {
                if (errno == ENOSPC) {
                        puts("All key slots full.");
                        return EXIT_PARAMS;
                }
                if (errno == EEXIST) {
                        printf("Key slot %d is full, please select another one.\n", global->slot);
                        return EXIT_PARAMS;
                }
                return error(device);
        }

        printf("Key slot %d created.\n", add.slot);
        return EXIT_SUCCESS;
}

//==============================================================================
/**
 * @brief  Action luksKillSlot.
 */
//==============================================================================
static int luks_kill_slot(const char *device, const char *slot)
{
        char *end;
        long s = strtol(slot, &end, 10);
        if ((*end != '\0') or (s < 0) or (s >= CRYPT_SLOTS)) {
                printf("Invalid key slot: %s\n", slot);
                return EXIT_PARAMS;
        }

        if (device_request(device, IOCTL_CRYPT__GET_INFO, &global->info) != 0) {
                return error(device);
        }

        int active = 0;
        for (int i = 0; i < CRYPT_SLOTS; i++) {
                active += global->info.slot_iterations[i] ? 1 : 0;
        }

        if (global->info.luks and (active == 1) and global->info.slot_iterations[s]) {
                if (not confirm("This is the last key slot. Device will become unusable after purging this "
                                "key.")) {
                        return EXIT_PARAMS;
                }
        }

        if (not get_key("Enter any remaining passphrase: ", false)) {
                return EXIT_PARAMS;
        }

        CRYPT_key_t key = {.key = global->key.data, .key_len = global->key.len, .slot = s};

        if (device_request(device, IOCTL_CRYPT__KILL_SLOT, &key) != 0) {
                if (errno == ENOENT) {
                        printf("Key slot %ld is not active.\n", s);
                        return EXIT_PARAMS;
                }
                return error(device);
        }

        return EXIT_SUCCESS;
}

//==============================================================================
/**
 * @brief  Action isLuks.
 */
//==============================================================================
static int luks_is_luks(const char *device)
{
        if (device_request(device, IOCTL_CRYPT__GET_INFO, &global->info) != 0) {
                return exit_code(errno);
        }

        return global->info.luks ? EXIT_SUCCESS : EXIT_PARAMS;
}

//==============================================================================
/**
 * @brief  Action benchmark.
 */
//==============================================================================
static int luks_benchmark(void)
{
        CRYPT_benchmark_t bench = {
                .cipher = global->cipher,
                .key_size = global->key_size,
        };

        puts("# Tests are approximate using memory only (no storage IO).");

        if (device_request(NULL, IOCTL_CRYPT__BENCHMARK, &bench) != 0) {
                return error("benchmark");
        }

        const char *cipher = global->cipher ? global->cipher : "aes-xts-plain64";
        const char *iv = strrchr(cipher, '-');
        int len = iv ? (iv - cipher) : cast(int, strlen(cipher));
        uint bits = global->key_size ? global->key_size : ((strstr(cipher, "-xts") != NULL) ? 512 : 256);

        printf("PBKDF2-sha1     %8lu iterations per second for 256-bit key\n",
                cast(unsigned long, bench.pbkdf2_sha1));
        printf("PBKDF2-sha256   %8lu iterations per second for 256-bit key\n",
                cast(unsigned long, bench.pbkdf2_sha256));
        puts("#     Algorithm |       Key |      Encryption |      Decryption");
        printf("%15.*s   %7ub   %9lu.%lu MiB/s   %9lu.%lu MiB/s\n", len, cipher, bits,
                cast(unsigned long, bench.encrypt / 1024),
                cast(unsigned long, (bench.encrypt % 1024) * 10 / 1024),
                cast(unsigned long, bench.decrypt / 1024),
                cast(unsigned long, (bench.decrypt % 1024) * 10 / 1024));

        printf("# Hardware:%s%s%s%s\n", (bench.hardware & CRYPT_BENCHMARK_HW__CIPHER) ? " AES" : "",
                (bench.hardware & CRYPT_BENCHMARK_HW__SHA1) ? " SHA-1" : "",
                (bench.hardware & CRYPT_BENCHMARK_HW__SHA256) ? " SHA-256" : "",
                bench.hardware ? "" : " none");

        return EXIT_SUCCESS;
}

//==============================================================================
/**
 * @brief  Parse number of option.
 *
 * @param  str          text
 * @param  val          value
 *
 * @return true on success.
 */
//==============================================================================
static bool parse_number(const char *str, u32_t *val)
{
        char *end;
        unsigned long v = strtoul(str, &end, 10);
        *val = v;
        return str[0] and (*end == '\0');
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
        global->slot = -1;

        const char *args[3] = {NULL, NULL, NULL};
        int nargs = 0;

        for (int i = 1; i < argc; i++) {
                const char *a = argv[i];
                const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
                bool has_value = true;
                u32_t num = 0;

                if (isstreq(a, "--help")) {
                        usage(argv[0]);
                        return EXIT_SUCCESS;

                } else if (isstreq(a, "-q") or isstreq(a, "--batch-mode")) {
                        global->batch = true;
                        has_value = false;

                } else if (not v and (a[0] == '-') and a[1]) {
                        printf("Option %s requires value.\n", a);
                        return EXIT_PARAMS;

                } else if (isstreq(a, "-c") or isstreq(a, "--cipher")) {
                        global->cipher = v;

                } else if (isstreq(a, "-h") or isstreq(a, "--hash")) {
                        global->hash = v;

                } else if (isstreq(a, "-d") or isstreq(a, "--key-file")) {
                        global->key_file = v;

                } else if (isstreq(a, "--type")) {
                        if (not isstreq(v, "luks1") and not isstreq(v, "luks")) {
                                printf("Type %s is not supported (only luks1).\n", v);
                                return EXIT_PARAMS;
                        }

                } else if ((a[0] == '-') and a[1]) {
                        if (not parse_number(v, &num)) {
                                printf("Invalid value of option %s: %s\n", a, v);
                                return EXIT_PARAMS;
                        }

                        if (isstreq(a, "-s") or isstreq(a, "--key-size")) {
                                global->key_size = num;
                        } else if (isstreq(a, "-i") or isstreq(a, "--iter-time")) {
                                global->iter_time = num;
                        } else if (isstreq(a, "--pbkdf-force-iterations")) {
                                global->iterations = num;
                        } else if (isstreq(a, "--align-payload")) {
                                global->align = num;
                        } else if (isstreq(a, "-S") or isstreq(a, "--key-slot")) {
                                global->slot = num;
                        } else if (isstreq(a, "--wrbuf")) {
                                global->wrbuf = num;
                        } else {
                                printf("Unknown option: %s\n", a);
                                return EXIT_PARAMS;
                        }

                } else {
                        has_value = false;
                        if (nargs < 3) {
                                args[nargs++] = a;
                        } else {
                                puts("Too many arguments.");
                                return EXIT_PARAMS;
                        }
                }

                if (has_value) {
                        i++;
                }
        }

        const char *action = args[0];
        int r = EXIT_PARAMS;

        if (not action) {
                usage(argv[0]);

        } else if (isstreq(action, "luksFormat") and (nargs == 2)) {
                r = luks_format(args[1]);

        } else if ((isstreq(action, "open") or isstreq(action, "luksOpen")) and (nargs == 3)) {
                r = luks_open(args[1], args[2]);

        } else if ((isstreq(action, "close") or isstreq(action, "luksClose")) and (nargs == 2)) {
                r = luks_close(args[1]);

        } else if (isstreq(action, "status") and (nargs == 2)) {
                r = luks_status(args[1]);

        } else if (isstreq(action, "luksDump") and (nargs == 2)) {
                r = luks_dump(args[1]);

        } else if (isstreq(action, "luksAddKey") and (nargs >= 2)) {
                r = luks_add_key(args[1], args[2]);

        } else if (isstreq(action, "luksKillSlot") and (nargs == 3)) {
                r = luks_kill_slot(args[1], args[2]);

        } else if (isstreq(action, "isLuks") and (nargs == 2)) {
                r = luks_is_luks(args[1]);

        } else if (isstreq(action, "benchmark") and (nargs == 1)) {
                r = luks_benchmark();

        } else {
                printf("Unknown action or wrong arguments: %s (see --help)\n", action);
        }

        key_free(&global->key);
        key_free(&global->new_key);

        return r;
}

/*==============================================================================
  End of file
==============================================================================*/
