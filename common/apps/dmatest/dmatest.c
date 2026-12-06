/*==============================================================================
@file   dmatest.c

@author Daniel Zorychta

@brief  Test of DMA memory-to-memory transfers (IOCTL_DMA__TRANSFER).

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
 * Several threads copy data by DMA at the same time. Buffers are located in
 * program heap (usually external RAM) and in shared memory (usually internal
 * RAM), transfers are done in all four directions with various sizes and
 * alignments. Before each transfer destination buffer is read, so it is present
 * in data cache: missing cache invalidation is detected as wrong data. Bytes
 * around destination are checked too.
 *
 * DMA driver shall be initialized: modprobe -i DMA 0 0 /dev/DMA
 */

/*==============================================================================
  Include files
==============================================================================*/
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dnx/os.h>
#include <dnx/thread.h>
#include <sys/ioctl.h>
#include <sys/shm.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define DEFAULT_DEVICE     "/dev/DMA"
#define DEFAULT_THREADS    4
#define DEFAULT_ITERATIONS 2000
#define DEFAULT_SIZE       8192
#define MAX_THREADS        8
#define MAX_SIZE           65535 /* byte transfers: up to 65535 data items */
#define SHM_NAME           "dmatest"
#define GUARD              32
#define MAX_OFFSET         32
#define BUSY_RETRIES       1000

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
#ifdef IOCTL_DMA__TRANSFER
typedef struct {
        u32_t id;
        tid_t tid;
        u8_t *heap_src;
        u8_t *heap_dst;
        u8_t *shm_src;
        u8_t *shm_dst;
        u32_t seed;
        u32_t done;   /* number of verified transfers */
        u32_t errors; /* number of wrong transfers */
        u32_t busy;   /* number of EBUSY answers (no free stream) */
        u64_t bytes;
        char msg[128]; /* description of first error */
} job_t;
#endif

/*==============================================================================
  Local function prototypes
==============================================================================*/

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
#ifdef IOCTL_DMA__TRANSFER
        job_t job[MAX_THREADS];
#endif
        int fd;
        u32_t threads;
        u32_t iterations;
        u32_t size;
};

#ifdef IOCTL_DMA__TRANSFER
static const thread_attr_t THREAD_ATTR = {
        .stack_depth = STACK_DEPTH_MEDIUM,
        .priority = PRIORITY_NORMAL,
        .detached = false,
};

static const char *const DIRECTION[] = {"heap->heap", "heap->shm", "shm->heap", "shm->shm"};
#endif

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(dmatest, STACK_DEPTH_LOW);

/*==============================================================================
  Function definitions
==============================================================================*/
#ifdef IOCTL_DMA__TRANSFER
//==============================================================================
/**
 * @brief  Function returns random number (LCG, repeatable sequence).
 *
 * @param  seed         generator state
 *
 * @return Random number.
 */
//==============================================================================
static u32_t rnd(u32_t *seed)
{
        *seed = (*seed * 1103515245) + 12345;
        return (*seed >> 16) | (*seed << 16);
}

//==============================================================================
/**
 * @brief  Function returns byte of data pattern.
 *
 * @param  key          pattern key (different for each transfer)
 * @param  i            byte index
 *
 * @return Pattern byte.
 */
//==============================================================================
static u8_t pattern(u32_t key, size_t i)
{
        return (u8_t)((key * 31) + (key >> 8) + i + ((i >> 8) * 7));
}

//==============================================================================
/**
 * @brief  Function copy memory by DMA. Waits if there is no free stream.
 *
 * @param  job          thread job
 * @param  dst          destination
 * @param  src          source
 * @param  size         size in bytes
 *
 * @return 0 on success, otherwise errno value.
 */
//==============================================================================
static int dma_copy(job_t *job, u8_t *dst, u8_t *src, size_t size)
{
        DMA_transfer_t transfer = {.src = src, .dst = dst, .size = size};

        for (u32_t i = 0; i < BUSY_RETRIES; i++) {
                if (ioctl(global->fd, IOCTL_DMA__TRANSFER, &transfer) == 0) {
                        return 0;
                }

                if (errno != EBUSY) {
                        return errno;
                }

                job->busy++;
                msleep(1);
        }

        return EBUSY;
}

//==============================================================================
/**
 * @brief  Function does single transfer and verifies result.
 *
 * @param  job          thread job
 * @param  it           iteration number
 * @param  msg          description of error (filled on error)
 * @param  len          size of description buffer
 *
 * @return true on success.
 */
//==============================================================================
static bool test_transfer(job_t *job, u32_t it, char *msg, size_t len)
{
        const u32_t dir = it % 4;
        u8_t *src_area = (dir < 2) ? job->heap_src : job->shm_src;
        u8_t *dst_area = (dir & 1) ? job->shm_dst : job->heap_dst;

        /* DMA data width depends on alignment of addresses and size */
        const u32_t width = 1 << (rnd(&job->seed) % 3);

        /* every second transfer is small, so whole destination is in cache */
        const u32_t limit = ((it / 4) & 1) ? global->size : ((global->size < 256) ? global->size : 256);

        size_t size = (rnd(&job->seed) % (limit / width)) * width + width;
        size_t soff = (rnd(&job->seed) % (MAX_OFFSET / width)) * width;
        size_t doff = (rnd(&job->seed) % (MAX_OFFSET / width)) * width;

        u8_t *src = src_area + GUARD + soff;
        u8_t *dst = dst_area + GUARD + doff;

        const u32_t key = (job->id << 24) ^ it;
        const u32_t old = key ^ 0x5A5A5A5A;
        const size_t area = GUARD + doff + size + GUARD;

        for (size_t i = 0; i < size; i++) {
                src[i] = pattern(key, i);
        }

        for (size_t i = 0; i < area; i++) {
                dst_area[i] = pattern(old, i);
        }

        /* load destination to data cache */
        const volatile u8_t *line = dst_area;
        for (size_t i = 0; i < area; i++) {
                (void)line[i];
        }

        int err = dma_copy(job, dst, src, size);
        if (err) {
                snprintf(msg, len, "it %u: %s, size %u: %s", (uint)it, DIRECTION[dir], (uint)size,
                        strerror(err));
                return false;
        }

        for (size_t i = 0; i < area; i++) {
                const bool inside = (i >= (GUARD + doff)) && (i < (GUARD + doff + size));
                const u8_t expected = inside ? pattern(key, i - GUARD - doff) : pattern(old, i);
                const u8_t got = dst_area[i];

                if (got != expected) {
                        snprintf(msg, len, "it %u: %s, size %u, offsets %u/%u: %s byte %d is %02X, not %02X",
                                (uint)it, DIRECTION[dir], (uint)size, (uint)soff, (uint)doff,
                                inside ? "data" : "guard", (int)(i - GUARD - doff), got, expected);
                        return false;
                }
        }

        job->done++;
        job->bytes += size;

        return true;
}

//==============================================================================
/**
 * @brief  Test thread.
 *
 * @param  arg          thread job
 *
 * @return 0
 */
//==============================================================================
static int test_thread(void *arg)
{
        job_t *job = arg;

        for (u32_t it = 0; it < global->iterations; it++) {
                char msg[sizeof(job->msg)];

                if (!test_transfer(job, it, msg, sizeof(msg))) {

                        /* keep description of first error */
                        if (job->errors == 0) {
                                memcpy(job->msg, msg, sizeof(msg));
                        }

                        if (++job->errors >= 10) {
                                break;
                        }
                }
        }

        return 0;
}

//==============================================================================
/**
 * @brief  Function returns name of memory region of selected address.
 *
 * @param  ptr          address
 *
 * @return Region name.
 */
//==============================================================================
static const char *region_name(const void *ptr)
{
        mem_region_info_t info;

        for (size_t i = 0; get_memory_region_info(i, &info) == 0; i++) {
                if (((u32_t)ptr >= info.address) && (((u32_t)ptr - info.address) < info.size)) {
                        return info.name_ref;
                }
        }

        return "?";
}

//==============================================================================
/**
 * @brief  Function runs test.
 *
 * @param  device       DMA device path
 *
 * @return EXIT_SUCCESS or EXIT_FAILURE.
 */
//==============================================================================
static int run_test(const char *device)
{
        const size_t area = GUARD + MAX_OFFSET + global->size + GUARD;
        const size_t shm_size = area * 2 * global->threads;
        int status = EXIT_FAILURE;
        void *shm = NULL;
        size_t sz = 0;

        global->fd = open(device, O_RDWR);
        if (global->fd < 0) {
                perror(device);
                return EXIT_FAILURE;
        }

        shmrm(SHM_NAME); /* remove region of interrupted test */

        if (shmget(SHM_NAME, shm_size) != 0) {
                perror("shared memory");
                goto close_device;
        }

        if (shmat(SHM_NAME, &shm, &sz) != 0) {
                perror("shared memory");
                goto remove_shm;
        }

        for (u32_t i = 0; i < global->threads; i++) {
                job_t *job = &global->job[i];

                job->id = i;
                job->seed = (i + 1) * 2654435761U + (u32_t)get_uptime_ms();
                job->shm_src = (u8_t *)shm + (2 * i * area);
                job->shm_dst = job->shm_src + area;
                job->heap_src = malloc(area);
                job->heap_dst = malloc(area);

                if (!job->heap_src || !job->heap_dst) {
                        perror("heap");
                        goto free_buffers;
                }
        }

        printf("heap: %p (%s), shared memory: %p (%s)\n", global->job[0].heap_dst,
                region_name(global->job[0].heap_dst), shm, region_name(shm));

        printf("%u threads, %u transfers each, up to %u B\n", (uint)global->threads, (uint)global->iterations,
                (uint)global->size);

        clock_t tref = get_uptime_ms();

        for (u32_t i = 0; i < global->threads; i++) {
                global->job[i].tid = thread_create(test_thread, &THREAD_ATTR, &global->job[i]);

                if (!global->job[i].tid) {
                        perror("thread");
                }
        }

        u32_t done = 0, errors = 0, busy = 0, started = 0;
        u64_t bytes = 0;

        for (u32_t i = 0; i < global->threads; i++) {
                job_t *job = &global->job[i];

                if (!job->tid) {
                        continue;
                }

                thread_join(job->tid, NULL);
                started++;

                done += job->done;
                errors += job->errors;
                busy += job->busy;
                bytes += job->bytes;

                if (job->errors) {
                        printf("thread %u: %u errors, first: %s\n", (uint)i, (uint)job->errors, job->msg);
                }
        }

        printf("passed: %u, failed: %u, busy: %u, %u KiB in %u ms\n", (uint)done, (uint)errors, (uint)busy,
                (uint)(bytes / 1024), (uint)(get_uptime_ms() - tref));

        if ((errors == 0) && (started == global->threads)) {
                puts("OK");
                status = EXIT_SUCCESS;
        } else {
                puts("FAILED");
        }

free_buffers:
        for (u32_t i = 0; i < global->threads; i++) {
                free(global->job[i].heap_src);
                free(global->job[i].heap_dst);
        }

        shmdt(SHM_NAME);
remove_shm:
        shmrm(SHM_NAME);
close_device:
        close(global->fd);

        return status;
}
#endif

//==============================================================================
/**
 * @brief  Program main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        const char *device = DEFAULT_DEVICE;
        bool help = false;

        global->threads = DEFAULT_THREADS;
        global->iterations = DEFAULT_ITERATIONS;
        global->size = DEFAULT_SIZE;

        for (int i = 1; i < argc; i++) {
                if ((strcmp(argv[i], "-t") == 0) && ((i + 1) < argc)) {
                        global->threads = atoi(argv[++i]);
                } else if ((strcmp(argv[i], "-n") == 0) && ((i + 1) < argc)) {
                        global->iterations = atoi(argv[++i]);
                } else if ((strcmp(argv[i], "-s") == 0) && ((i + 1) < argc)) {
                        global->size = atoi(argv[++i]);
                } else if (argv[i][0] != '-') {
                        device = argv[i];
                } else {
                        help = true;
                }
        }

        if (help || (global->threads < 1) || (global->threads > MAX_THREADS) || (global->size < 4) ||
                (global->size > MAX_SIZE)) {

                printf("Usage: %s [options] [device]\n", argv[0]);
                printf("  -t <threads>  number of threads, 1-%d (default %d)\n", MAX_THREADS,
                        DEFAULT_THREADS);
                printf("  -n <count>    transfers of each thread (default %d)\n", DEFAULT_ITERATIONS);
                printf("  -s <B>        maximum transfer size, 4-%d (default %d)\n", MAX_SIZE, DEFAULT_SIZE);
                printf("  device        DMA device (default %s)\n", DEFAULT_DEVICE);
                return EXIT_FAILURE;
        }

#ifdef IOCTL_DMA__TRANSFER
        return run_test(device);
#else
        (void)device;
        puts("DMA driver is not enabled");
        return EXIT_FAILURE;
#endif
}

/*==============================================================================
  End of file
==============================================================================*/
