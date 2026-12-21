/*==============================================================================
File    rwmodetest.c

Author  Daniel Zorychta

Brief   Test of file read and write modes (IOCTL_VFS__*_RD_MODE and
        IOCTL_VFS__*_WR_MODE): FIFO and UART connected to the echo device of
        the test board (/dev/ttyS2).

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
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <dnx/os.h>
#include <dnx/thread.h>

/*==============================================================================
  Local macros
==============================================================================*/
#define FIFO           "/tmp/rwmodetest"
#define UART           "/dev/ttyS2"
#define WRITE_DELAY_MS 300
#define BURST_LEN      4096

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        unsigned executed;
        unsigned failed;
        unsigned skipped;
        char buf[BURST_LEN];
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(rwmodetest, STACK_DEPTH_LOW);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  Count and print result of check.
 *
 * @param  ok           result
 * @param  name         name of check
 */
//==============================================================================
static void check(bool ok, const char *name)
{
        global->executed++;
        if (not ok) {
                global->failed++;
        }
        printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
}

//==============================================================================
/**
 * @brief  Thread writes 3 bytes to FIFO after delay.
 *
 * @param  arg          file descriptor
 */
//==============================================================================
static int writer(void *arg)
{
        int fd = *(int *)arg;
        msleep(WRITE_DELAY_MS);
        return (write(fd, "abc", 3) == 3) ? 0 : 1;
}

//==============================================================================
/**
 * @brief  Read modes of FIFO.
 */
//==============================================================================
static void test_fifo(void)
{
        unlink(FIFO);
        int fd = (mkfifo(FIFO, 0666) == 0) ? open(FIFO, O_RDWR) : -1;
        check(fd >= 0, "fifo: create and open");
        if (fd < 0) {
                return;
        }

        char buf[8];

        ioctl(fd, IOCTL_VFS__NON_BLOCKING_RD_MODE);
        u32_t t0 = get_uptime_ms();
        int n = read(fd, buf, sizeof(buf));
        check((n == 0) and (get_uptime_ms() - t0 < WRITE_DELAY_MS / 2),
                "fifo: non-blocking read of empty FIFO");

        ioctl(fd, IOCTL_VFS__NON_STRICT_RD_MODE);
        const thread_attr_t attr = {
                .stack_depth = STACK_DEPTH_LOW,
                .priority = PRIORITY_NORMAL,
                .detached = false,
        };
        tid_t tid = thread_create(writer, &attr, &fd);
        t0 = get_uptime_ms();
        n = read(fd, buf, sizeof(buf));
        u32_t dt = get_uptime_ms() - t0;
        thread_join(tid, NULL);
        check((n > 0) and (dt >= WRITE_DELAY_MS / 2), "fifo: non-strict read waits for the first data");
        check((n > 0) and (buf[0] == 'a'), "fifo: non-strict read returns data");

        ioctl(fd, IOCTL_VFS__NON_BLOCKING_RD_MODE);
        while (read(fd, buf, sizeof(buf)) > 0) {
        }

        write(fd, "xy", 2);
        ioctl(fd, IOCTL_VFS__NON_STRICT_RD_MODE);
        n = read(fd, buf, sizeof(buf));
        check((n == 2) and (memcmp(buf, "xy", 2) == 0), "fifo: non-strict read of available data");

        close(fd);
        unlink(FIFO);
}

//==============================================================================
/**
 * @brief  Write modes of UART.
 */
//==============================================================================
static void test_uart(void)
{
        int fd = open(UART, O_RDWR);
        if (fd < 0) {
                printf("SKIP: " UART " does not exist\n");
                global->skipped++;
                return;
        }

        memset(global->buf, 'U', sizeof(global->buf));

        ioctl(fd, IOCTL_VFS__NON_BLOCKING_WR_MODE);
        int n = write(fd, global->buf, sizeof(global->buf));
        check((n > 0) and (n < (int)sizeof(global->buf)),
                "uart: non-blocking write is limited by free space");

        ioctl(fd, IOCTL_VFS__DEFAULT_WR_MODE);
        n = write(fd, global->buf, 512);
        check(n == 512, "uart: default write waits for free space");

        /* remove echo from receive buffer */
        ioctl(fd, IOCTL_VFS__NON_BLOCKING_RD_MODE);
        do {
                msleep(200);
        } while (read(fd, global->buf, sizeof(global->buf)) > 0);

        close(fd);
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        (void)argc;
        (void)argv;

        test_fifo();
        test_uart();

        printf("\nSUMMARY: executed: %u, passed: %u, failed: %u, skipped: %u\n", global->executed,
                global->executed - global->failed, global->failed, global->skipped);

        return global->failed ? EXIT_FAILURE : EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
