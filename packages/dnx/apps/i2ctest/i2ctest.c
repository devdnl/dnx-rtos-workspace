/*==============================================================================
File    i2ctest.c

Author  Daniel Zorychta

Brief   Test of I2C driver: master and slave mode on two connected buses.

        MIT License

        Copyright (C) 2027 Daniel Zorychta <daniel.zorychta@gmail.com>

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
 * The first bus works as master, the second one as slave. Both buses have to be
 * connected by wires (SDA-SDA, SCL-SCL) and pulled up, e.g. Raspberry Pi Pico:
 * GP4-GP6 (SDA), GP5-GP7 (SCL).
 *
 * The slave thread works as memory with 1-byte register address. Transfers have
 * sizes around size of hardware FIFO, data are read after repeated START. In
 * tests 'late slave' the thread handles each transfer after delay, so the next
 * one can be already on the bus.
 */

/*==============================================================================
  Include files
==============================================================================*/
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#include <dnx/misc.h>
#include <dnx/thread.h>
#include <sys/ioctl.h>
#include "i2cbus.h" // packages/dnx/apps/i2cdetect

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define DEFAULT_MASTER  "0"
#define DEFAULT_SLAVE   "1"
#define DEFAULT_ADDRESS 0x42
#define DEFAULT_LOOPS   1

#define MAX_LEN      300
#define MEMORY_SIZE  (256 + MAX_LEN)
#define REGISTER     5
#define LATE_DELAY   30   /* [ms] */
#define SLAVE_WAIT   500  /* [ms] */
#define SLAVE_ANSWER 3000 /* [ms] */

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
        i2cbus_t master;
        i2cbus_t slave;
        u16_t address;

        /* slave thread */
        u8_t memory[MEMORY_SIZE];
        u8_t rx[MAX_LEN + 1];
        volatile u32_t writes; /* number of transfers received from the master */
        volatile int slave_err;
        volatile int delay;
        volatile bool stop;

        /* master */
        u8_t src[MAX_LEN];
        u8_t dst[MAX_LEN];
        int passed;
        int failed;
};

static const thread_attr_t THREAD_ATTR = {
        .stack_size = STACK_SIZE_1K,
        .priority = PRIORITY_NORMAL,
        .detached = false,
};

static const u16_t LENGTH[] = {1, 2, 7, 8, 9, 15, 16, 17, 31, 32, 33, 64, 255, MAX_LEN};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(i2ctest, STACK_SIZE_1K);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  Slave: memory with 1-byte register address.
 *
 * @param  arg          not used
 *
 * @return Thread status.
 */
//==============================================================================
static int slave_thread(void *arg)
{
        UNUSED_ARG1(arg);

        u8_t reg = 0;

        while (not global->stop) {
                I2C_selection_t selection = {.timeout_ms = SLAVE_WAIT};

                if (ioctl(global->slave.fd, IOCTL_I2C__SLAVE_WAIT_FOR_SELECTION, &selection) != 0) {
                        if (errno == ETIME) {
                                continue;
                        }

                        global->slave_err = errno;
                        break;
                }

                if (global->delay > 0) {
                        msleep(global->delay);
                }

                if (selection.RD_addr) {
                        if (write(global->slave.fd, &global->memory[reg], MAX_LEN) < 0) {
                                global->slave_err = errno;
                        }

                } else {
                        ssize_t n = read(global->slave.fd, global->rx, sizeof(global->rx));
                        if (n > 0) {
                                reg = global->rx[0];
                                memcpy(&global->memory[reg], &global->rx[1], n - 1);

                        } else if (n < 0) {
                                global->slave_err = errno;
                        }

                        global->writes++;
                }
        }

        return 0;
}

//==============================================================================
/**
 * @brief  Wait until slave thread handles selected number of write transfers.
 *
 * @param  writes       value of transfer counter
 *
 * @return true on success.
 */
//==============================================================================
static bool wait_for_slave(u32_t writes)
{
        for (int t = 0; (t < SLAVE_ANSWER) and (global->writes != writes); t += 5) {
                msleep(5);
        }

        return global->writes == writes;
}

//==============================================================================
/**
 * @brief  Show result of test.
 *
 * @param  name         name of test
 * @param  len          length of transfer
 * @param  ok           result
 *
 * @return Value of ok argument.
 */
//==============================================================================
static bool result(const char *name, int len, bool ok)
{
        int err = errno;

        if (ok) {
                global->passed++;
                printf("%-24s %3d B: ok\n", name, len);
        } else {
                global->failed++;
                printf("%-24s %3d B: FAILED (%s)\n", name, len, err ? strerror(err) : "wrong data");
        }

        if (global->slave_err) {
                printf("  slave: %s\n", strerror(global->slave_err));
                global->slave_err = 0;
        }

        errno = 0;
        return ok;
}

//==============================================================================
/**
 * @brief  Write data to slave memory and read them back.
 *
 * @param  len          length
 * @param  seed         data pattern
 *
 * @return true on success.
 */
//==============================================================================
static bool write_read(int len, u8_t seed)
{
        for (int i = 0; i < len; i++) {
                global->src[i] = (i * 7) + seed;
        }
        memset(global->dst, 0, sizeof(global->dst));

        return i2cbus_write(&global->master, REGISTER, global->src, len) and
                i2cbus_read(&global->master, REGISTER, global->dst, len) and
                (memcmp(global->src, global->dst, len) == 0);
}

//==============================================================================
/**
 * @brief  Slave handles transfers too late.
 */
//==============================================================================
static void test_late_slave(void)
{
        static const char TEXT[] = "0123456789abcdefghijklmnop";
        const int len = sizeof(TEXT) - 1;

        global->delay = LATE_DELAY;
        memset(global->memory, 0, sizeof(global->memory));

        /* short transfers one after another */
        u32_t writes = global->writes;
        bool ok = true;
        for (int i = 0; (i < 4) and ok; i++) {
                ok = i2cbus_write(&global->master, REGISTER + i, &TEXT[i], 1);
        }
        ok = ok and wait_for_slave(writes + 4) and (memcmp(&global->memory[REGISTER], TEXT, 4) == 0);
        result("late slave, 4 transfers", 1, ok);

        /* longer than FIFO */
        ok = i2cbus_write(&global->master, REGISTER, TEXT, len) and
                i2cbus_read(&global->master, REGISTER, global->dst, len) and
                (memcmp(TEXT, global->dst, len) == 0);
        result("late slave", len, ok);

        global->delay = 0;
}

//==============================================================================
/**
 * @brief  Run all tests (buses are opened).
 *
 * @param  loops        number of repetitions
 *
 * @return Program status.
 */
//==============================================================================
static int run(int loops)
{
        errno = 0;

        if (not i2cbus_select(&global->master, global->address, 1)) {
                perror("i2ctest: master");
                return EXIT_FAILURE;
        }

        u8_t byte = 0;
        bool ok = not i2cbus_write(&global->master, 0, &byte, 1);
        int err = errno;
        if (ok and (err == ETIME)) {
                printf("i2ctest: bus is blocked: check pull-up resistors\n");
                return EXIT_FAILURE;
        }
        errno = 0;
        if (not result("no slave: no answer", 1, ok)) {
                printf("i2ctest: address 0x%02X is used by other device (option -a)\n", global->address);
                return EXIT_FAILURE;
        }

        I2C_config_t cfg = {
                .address = global->address,
                .sub_addr_mode = I2C_SUB_ADDR_MODE__DISABLED,
                .addr_10bit = global->address > 0x7F,
                .mode = I2C_MODE__SLAVE,
        };

        if (ioctl(global->slave.fd, IOCTL_I2C__CONFIGURE, &cfg) != 0) {
                perror("i2ctest: slave");
                return EXIT_FAILURE;
        }

        tid_t tid = thread_create(slave_thread, &THREAD_ATTR, NULL);
        if (tid == 0) {
                perror("i2ctest: thread");
                return EXIT_FAILURE;
        }

        if (not result("connection", 1, write_read(1, 0x5A))) {
                printf("i2ctest: no answer of slave: check connection SDA-SDA, SCL-SCL\n");

        } else {
                for (int n = 0; n < loops; n++) {
                        for (size_t i = 0; i < ARRAY_SIZE(LENGTH); i++) {
                                result("write, read", LENGTH[i], write_read(LENGTH[i], LENGTH[i] + n));
                        }

                        /* read without register address */
                        i2cbus_select(&global->master, global->address, 0);
                        memset(global->dst, 0, sizeof(global->dst));
                        ok = i2cbus_read(&global->master, 0, global->dst, 40) and
                                (memcmp(global->src, global->dst, 40) == 0);
                        result("read", 40, ok);
                        i2cbus_select(&global->master, global->address, 1);

                        test_late_slave();
                }
        }

        global->stop = true;
        thread_join(tid, NULL);

        printf("passed: %d, failed: %d\n", global->passed, global->failed);

        return (global->failed == 0) ? EXIT_SUCCESS : EXIT_FAILURE;
}

//==============================================================================
/**
 * @brief  Print help message.
 *
 * @param  name         program name
 */
//==============================================================================
static void print_help(const char *name)
{
        printf("Usage: %s [-a ADDRESS] [-n LOOPS] [MASTER SLAVE]\n", name);
        printf("Test of two I2C buses connected together (SDA-SDA, SCL-SCL, pull-ups).\n");
        printf("  MASTER, SLAVE  bus numbers or device files (default %s %s)\n", DEFAULT_MASTER,
                DEFAULT_SLAVE);
        printf("  -a ADDRESS     slave address, 10-bit when > 0x7F (default 0x%02X)\n", DEFAULT_ADDRESS);
        printf("  -n LOOPS       number of repetitions (default %d)\n", DEFAULT_LOOPS);
}

//==============================================================================
/**
 * @brief  Main function.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        const char *bus[2] = {DEFAULT_MASTER, DEFAULT_SLAVE};
        int buses = 0;
        unsigned long address = DEFAULT_ADDRESS;
        unsigned long loops = DEFAULT_LOOPS;
        bool valid = true;

        for (int i = 1; (i < argc) and valid; i++) {
                if (isstreq(argv[i], "-h") or isstreq(argv[i], "--help")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                } else if (isstreq(argv[i], "-a") and ((i + 1) < argc)) {
                        valid = i2cbus_number(argv[++i], &address) and (address <= 0x3FF);
                } else if (isstreq(argv[i], "-n") and ((i + 1) < argc)) {
                        valid = i2cbus_number(argv[++i], &loops);
                } else if ((argv[i][0] != '-') and (buses < 2)) {
                        bus[buses++] = argv[i];
                } else {
                        valid = false;
                }
        }

        if (not valid or (buses == 1) or isstreq(bus[0], bus[1])) {
                fprintf(stderr, "i2ctest: invalid arguments (-h: help)\n");
                return EXIT_FAILURE;
        }

        global->address = address;

        int status = EXIT_FAILURE;

        if (i2cbus_open(&global->master, bus[0])) {
                if (i2cbus_open(&global->slave, bus[1])) {
                        status = run(loops);
                        i2cbus_close(&global->slave);
                }
                i2cbus_close(&global->master);
        }

        return status;
}

/*==============================================================================
  End of file
==============================================================================*/
