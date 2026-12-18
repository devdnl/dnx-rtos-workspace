/*==============================================================================
File    memtest.c

Author  Daniel Zorychta

Brief   Memory test (RAM, external SDRAM): data bus, address bus, patterns,
        address in address, random data, byte and halfword access, bandwidth.

        The buffer is allocated from the heap of the program (memory regions
        are listed by -l) or the test runs at the selected address (-a, the
        memory must not be used by the system: content is destroyed). On CPUs
        with data cache (STM32F7/H7) the buffer should be bigger than the cache,
        the cache is flushed after each write phase.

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
#include <ctype.h>
#include <errno.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <dnx/misc.h>
#include <dnx/os.h>
#include <dnx/thread.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define DEFAULT_SIZE (64 * 1024)
#define MAX_REPORTS  10 //!< printed errors of each test
#define BANDWIDTH_MS 250
#define ETX          0x03

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
typedef volatile u32_t vu32_t;
typedef volatile u16_t vu16_t;
typedef volatile u8_t vu8_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        vu32_t *mem;
        size_t words;
        u32_t errors; // errors of current test
        u32_t total;  // all errors
        bool keep_going;
        bool interrupted;
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(memtest, STACK_DEPTH_LOW);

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
        printf("Usage: %s [-s SIZE] [-n PASSES] [-k] [-b] [-a ADDRESS -f] [-l]\n", name);
        printf("Memory test: data bus, address bus, patterns, random data, byte access.\n");
        printf("  -s SIZE     size of tested memory (suffix k, M), default 64k\n");
        printf("  -n PASSES   number of passes (default 1, 0: until CTRL+C)\n");
        printf("  -k          continue after error\n");
        printf("  -b          measure bandwidth (read, write, copy)\n");
        printf("  -a ADDRESS  test memory at address instead of heap buffer (content is\n");
        printf("              destroyed, memory must not be used by the system), needs -f\n");
        printf("  -l          list memory regions\n");
}

//==============================================================================
/**
 * @brief  Parse size with suffix k or M.
 *
 * @param  str          string
 * @param  value        result
 *
 * @return true on success.
 */
//==============================================================================
static bool parse_size(const char *str, unsigned long *value)
{
        char *end;
        *value = strtoul(str, &end, 0);
        if (end == str) {
                return false;
        }
        if ((*end == 'k') or (*end == 'K')) {
                *value *= 1024;
                end++;
        } else if ((*end == 'm') or (*end == 'M')) {
                *value *= 1024 * 1024;
                end++;
        }
        return *end == '\0';
}

//==============================================================================
/**
 * @brief  Check CTRL+C and termination request.
 *
 * @return true if test should finish.
 */
//==============================================================================
static bool interrupted(void)
{
        if (not global->interrupted) {
                clearerr(stdin);
                global->interrupted = process_is_terminate_requested() or (getchar() == ETX);
        }
        return global->interrupted;
}

//==============================================================================
/**
 * @brief  Report error.
 *
 * @param  addr         address
 * @param  expected     expected value
 * @param  read         read value
 * @param  bits         number of bits of value (8, 16, 32)
 *
 * @return true if test should continue.
 */
//==============================================================================
static bool report(const volatile void *addr, u32_t expected, u32_t read, int bits)
{
        global->errors++;
        global->total++;

        if (global->errors <= MAX_REPORTS) {
                int w = bits / 4;
                printf("\n  error at 0x%08lx: expected 0x%0*lx, read 0x%0*lx (bits 0x%0*lx)",
                        (unsigned long)(uintptr_t)addr, w, (unsigned long)expected, w, (unsigned long)read, w,
                        (unsigned long)(expected ^ read));
        }

        return global->keep_going;
}

//==============================================================================
/**
 * @brief  Data bus test: walking 1 and walking 0 on the first word.
 */
//==============================================================================
static void test_data_bus(void)
{
        vu32_t *p = global->mem;

        for (int bit = 0; bit < 32; bit++) {
                u32_t v = (u32_t)1 << bit;

                *p = v;
                cache_flush();
                if ((*p != v) and not report(p, v, *p, 32)) {
                        return;
                }

                *p = ~v;
                cache_flush();
                if ((*p != ~v) and not report(p, ~v, *p, 32)) {
                        return;
                }
        }
}

//==============================================================================
/**
 * @brief  Address bus test: words at power of two offsets (each address
 *         line must select other word).
 */
//==============================================================================
static void test_address_bus(void)
{
        vu32_t *p = global->mem;
        const u32_t PATTERN = 0xAAAAAAAA;
        const u32_t ANTI = 0x55555555;

        for (size_t off = 1; off < global->words; off <<= 1) {
                p[off] = PATTERN;
        }
        p[0] = ANTI;
        cache_flush();

        /* address line stuck high */
        for (size_t off = 1; off < global->words; off <<= 1) {
                if ((p[off] != PATTERN) and not report(&p[off], PATTERN, p[off], 32)) {
                        return;
                }
        }

        /* address line stuck low or shorted */
        for (size_t test = 1; test < global->words; test <<= 1) {
                p[test] = ANTI;
                cache_flush();

                if ((p[0] != ANTI) and not report(&p[0], ANTI, p[0], 32)) {
                        return;
                }

                for (size_t off = 1; off < global->words; off <<= 1) {
                        if ((off != test) and (p[off] != PATTERN) and
                                not report(&p[off], PATTERN, p[off], 32)) {
                                return;
                        }
                }

                p[test] = PATTERN;
        }
}

//==============================================================================
/**
 * @brief  Fill memory with pattern and verify.
 *
 * @param  pattern      pattern
 */
//==============================================================================
static void test_pattern(u32_t pattern)
{
        vu32_t *p = global->mem;

        for (size_t i = 0; i < global->words; i++) {
                p[i] = pattern;
        }
        cache_flush();

        for (size_t i = 0; i < global->words; i++) {
                if ((p[i] != pattern) and not report(&p[i], pattern, p[i], 32)) {
                        return;
                }
        }
}

//==============================================================================
/**
 * @brief  Each word contains own address (and inverted address in the
 *         second phase): detects aliasing of address lines.
 */
//==============================================================================
static void test_address_in_address(void)
{
        vu32_t *p = global->mem;

        for (int phase = 0; phase < 2; phase++) {
                u32_t x = phase ? 0xFFFFFFFF : 0;

                for (size_t i = 0; i < global->words; i++) {
                        p[i] = (u32_t)(uintptr_t)&p[i] ^ x;
                }
                cache_flush();

                for (size_t i = 0; i < global->words; i++) {
                        u32_t v = (u32_t)(uintptr_t)&p[i] ^ x;
                        if ((p[i] != v) and not report(&p[i], v, p[i], 32)) {
                                return;
                        }
                }
        }
}

//==============================================================================
/**
 * @brief  Random data (xorshift32).
 *
 * @param  seed         seed
 */
//==============================================================================
static void test_random(u32_t seed)
{
        vu32_t *p = global->mem;
        u32_t x = seed ? seed : 1;

        for (size_t i = 0; i < global->words; i++) {
                x ^= x << 13;
                x ^= x >> 17;
                x ^= x << 5;
                p[i] = x;
        }
        cache_flush();

        x = seed ? seed : 1;
        for (size_t i = 0; i < global->words; i++) {
                x ^= x << 13;
                x ^= x >> 17;
                x ^= x << 5;
                if ((p[i] != x) and not report(&p[i], x, p[i], 32)) {
                        return;
                }
        }
}

//==============================================================================
/**
 * @brief  Byte and halfword writes read as words (byte lanes, e.g. SDRAM
 *         NBL lines), word writes read as bytes.
 */
//==============================================================================
static void test_byte_access(void)
{
        vu8_t *b = (vu8_t *)global->mem;
        vu16_t *h = (vu16_t *)global->mem;
        size_t bytes = global->words * 4;

        for (size_t i = 0; i < bytes; i++) {
                b[i] = (u8_t)(i * 7 + 3);
        }
        cache_flush();

        for (size_t i = 0; i < global->words; i++) {
                size_t o = i * 4;
                u32_t v = (u32_t)(u8_t)(o * 7 + 3) | ((u32_t)(u8_t)((o + 1) * 7 + 3) << 8) |
                        ((u32_t)(u8_t)((o + 2) * 7 + 3) << 16) | ((u32_t)(u8_t)((o + 3) * 7 + 3) << 24);
                if ((global->mem[i] != v) and not report(&global->mem[i], v, global->mem[i], 32)) {
                        return;
                }
        }

        for (size_t i = 0; i < bytes / 2; i++) {
                h[i] = (u16_t)(i * 0x1F3 + 0x7A1);
        }
        cache_flush();

        for (size_t i = 0; i < bytes / 2; i++) {
                u16_t v = (u16_t)(i * 0x1F3 + 0x7A1);
                u16_t r = (u16_t)b[i * 2] | ((u16_t)b[i * 2 + 1] << 8);
                if ((r != v) and not report(&h[i], v, r, 16)) {
                        return;
                }
        }
}

//==============================================================================
/**
 * @brief  Measure bandwidth.
 */
//==============================================================================
static void bandwidth(void)
{
        vu32_t *p = global->mem;
        size_t n = global->words;
        u32_t sum = 0;

        for (int test = 0; test < 3; test++) {
                u64_t bytes = 0;
                u32_t t0 = get_uptime_ms();
                u32_t dt;

                do {
                        if (test == 0) {
                                for (size_t i = 0; i < n; i++) {
                                        p[i] = i;
                                }
                        } else if (test == 1) {
                                for (size_t i = 0; i < n; i++) {
                                        sum += p[i];
                                }
                        } else {
                                memmove((void *)p, (const void *)(p + n / 2), (n / 2) * 4);
                        }
                        bytes += (test == 2) ? (n / 2) * 4 : n * 4;
                        dt = (u32_t)get_uptime_ms() - t0;
                } while (dt < BANDWIDTH_MS);

                static const char *const NAME[] = {"write", "read", "copy"};
                u32_t kbs = (u32_t)((bytes * 1000) / (dt ? dt : 1) / 1024);
                printf("  %-5s %lu.%02lu MiB/s\n", NAME[test], (unsigned long)(kbs / 1024),
                        (unsigned long)((kbs % 1024) * 100 / 1024));
        }

        (void)sum;
}

//==============================================================================
/**
 * @brief  List memory regions.
 */
//==============================================================================
static void list_regions(void)
{
        mem_region_info_t info;
        printf("Region           Address     Size        Heap size   Heap usage\n");
        for (size_t i = 0; get_memory_region_info(i, &info) == 0; i++) {
                printf("%-16s 0x%08lx  %-10lu  %-10lu  %lu\n", info.name_ref ? info.name_ref : "?",
                        (unsigned long)info.address, (unsigned long)info.size, (unsigned long)info.heap_size,
                        (unsigned long)info.heap_usage);
        }
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        unsigned long size = DEFAULT_SIZE;
        unsigned long passes = 1;
        unsigned long address = 0;
        bool use_address = false;
        bool force = false;
        bool bw = false;

        for (int i = 1; i < argc; i++) {
                const char *a = argv[i];

                if (isstreq(a, "-s") and (i + 1 < argc)) {
                        if (not parse_size(argv[++i], &size) or (size < 64)) {
                                fprintf(stderr, "memtest: invalid size '%s'\n", argv[i]);
                                return EXIT_FAILURE;
                        }
                } else if (isstreq(a, "-n") and (i + 1 < argc)) {
                        passes = strtoul(argv[++i], NULL, 0);
                } else if (isstreq(a, "-a") and (i + 1 < argc)) {
                        if (not parse_size(argv[++i], &address)) {
                                fprintf(stderr, "memtest: invalid address '%s'\n", argv[i]);
                                return EXIT_FAILURE;
                        }
                        use_address = true;
                } else if (isstreq(a, "-f")) {
                        force = true;
                } else if (isstreq(a, "-k")) {
                        global->keep_going = true;
                } else if (isstreq(a, "-b")) {
                        bw = true;
                } else if (isstreq(a, "-l")) {
                        list_regions();
                        return EXIT_SUCCESS;
                } else if (isstreq(a, "-h") or isstreq(a, "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else {
                        fprintf(stderr, "memtest: invalid option '%s' (-h: help)\n", a);
                        return EXIT_FAILURE;
                }
        }

        size &= ~3UL;
        void *buf = NULL;

        if (use_address) {
                if (not force) {
                        fprintf(stderr, "memtest: test at address destroys memory content, use -f\n");
                        return EXIT_FAILURE;
                }
                if (address & 3) {
                        fprintf(stderr, "memtest: address must be aligned to 4 bytes\n");
                        return EXIT_FAILURE;
                }
                global->mem = (vu32_t *)(uintptr_t)address;
        } else {
                buf = malloc(size);
                if (not buf) {
                        fprintf(stderr, "memtest: %lu bytes not allocated: %s\n", size, strerror(errno));
                        return EXIT_FAILURE;
                }
                global->mem = buf;
        }

        global->words = size / 4;

        /* region of tested memory */
        const char *region = "?";
        mem_region_info_t info;
        for (size_t i = 0; get_memory_region_info(i, &info) == 0; i++) {
                if (((uintptr_t)global->mem >= info.address) and
                        ((uintptr_t)global->mem < (info.address + info.size))) {
                        region = info.name_ref ? info.name_ref : "?";
                }
        }

        printf("Memory 0x%08lx-0x%08lx (%lu bytes, region %s)\n", (unsigned long)(uintptr_t)global->mem,
                (unsigned long)((uintptr_t)global->mem + size - 1), size, region);

        ioctl(fileno(stdin), IOCTL_VFS__NON_BLOCKING_RD_MODE);

        static const struct {
                const char *name;
                int id;
        } TESTS[] = {
                {"data bus", 0},
                {"address bus", 1},
                {"pattern 0x00000000", 2},
                {"pattern 0xFFFFFFFF", 3},
                {"pattern 0xAAAAAAAA", 4},
                {"pattern 0x55555555", 5},
                {"address in address", 6},
                {"random data", 7},
                {"byte/halfword access", 8},
        };

        for (unsigned long pass = 1; ((passes == 0) or (pass <= passes)) and not interrupted(); pass++) {
                if ((passes != 1)) {
                        printf("Pass %lu\n", pass);
                }

                for (size_t t = 0; (t < ARRAY_SIZE(TESTS)) and not interrupted(); t++) {
                        global->errors = 0;

                        switch (TESTS[t].id) {
                        case 0:
                                test_data_bus();
                                break;
                        case 1:
                                test_address_bus();
                                break;
                        case 2:
                                test_pattern(0x00000000);
                                break;
                        case 3:
                                test_pattern(0xFFFFFFFF);
                                break;
                        case 4:
                                test_pattern(0xAAAAAAAA);
                                break;
                        case 5:
                                test_pattern(0x55555555);
                                break;
                        case 6:
                                test_address_in_address();
                                break;
                        case 7:
                                test_random(0x2545F491 * pass);
                                break;
                        case 8:
                                test_byte_access();
                                break;
                        }

                        if (global->errors) {
                                printf("\n  %-22s FAILED (%lu errors)\n", TESTS[t].name,
                                        (unsigned long)global->errors);
                                if (not global->keep_going) {
                                        global->interrupted = true;
                                }
                        } else {
                                printf("  %-22s OK\n", TESTS[t].name);
                        }
                }
        }

        if (bw and not global->interrupted) {
                printf("Bandwidth:\n");
                bandwidth();
        }

        ioctl(fileno(stdin), IOCTL_VFS__DEFAULT_RD_MODE);

        free(buf);

        if (global->total) {
                printf("memtest: %lu errors\n", (unsigned long)global->total);
                return EXIT_FAILURE;
        }

        printf("memtest: %s\n", global->interrupted ? "interrupted" : "OK");

        return global->interrupted ? EXIT_FAILURE : EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
