/*==============================================================================
@file    crctest.c

@author

@brief   ioctl requests of CRC driver in simulator. Program is started by
         sim-env/tests/crc.lua. Expected values are check values ("123456789")
         of published algorithms: CRC-32/MPEG-2, CRC-32/CKSUM and CRC-32/AIXM.

        MIT License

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
#include <errno.h>
#include <iso646.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <unistd.h>

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        unsigned failed;
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(crctest, STACK_SIZE_1K);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  Count and print failed check.
 *
 * @param  ok           check result
 * @param  name         check name
 */
//==============================================================================
static void check(bool ok, const char *name)
{
        if (not ok) {
                global->failed++;
                printf("FAILED: %s\n", name);
        }
}

//==============================================================================
/**
 * @brief  Check that request fails and errno is EINVAL.
 *
 * @param  fd           file descriptor of device
 * @param  request      request
 * @param  arg          request argument
 *
 * @return true when request is refused with EINVAL.
 */
//==============================================================================
static bool refused(int fd, int request, const void *arg)
{
        errno = 0;
        return (ioctl(fd, request, arg) == -1) and (errno == EINVAL);
}

//==============================================================================
/**
 * @brief  Calculate CRC of text "123456789".
 *
 * @param  fd           file descriptor of device
 *
 * @return CRC value, 0 on error.
 */
//==============================================================================
static uint32_t calculate(int fd)
{
        /* words are processed from the most significant byte */
        static const char data[] = "432187659";
        uint32_t crc = 0;

        lseek(fd, 0, SEEK_SET);
        if (write(fd, data, sizeof(data) - 1) != sizeof(data) - 1) {
                return 0;
        }

        lseek(fd, 0, SEEK_SET);
        return (read(fd, &crc, sizeof(crc)) == sizeof(crc)) ? crc : 0;
}

//==============================================================================
/**
 * @brief  Program main function.
 *
 * @param  argc         argument count
 * @param  argv         argument values (CRC device file)
 *
 * @return EXIT_SUCCESS when all checks passed.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        if (argc != 2) {
                printf("Usage: %s <device>\n", argv[0]);
                return EXIT_FAILURE;
        }

        FILE *f = fopen(argv[1], "r+");
        if (not f) {
                perror(argv[1]);
                return EXIT_FAILURE;
        }

        int fd = fileno(f);

        check(calculate(fd) == 0x0376E6E7, "default polynomial and initial value");

        uint32_t initial = 0;
        check(ioctl(fd, IOCTL_CRC__SET_INITIAL_VALUE, &initial) == 0, "set initial value");
        check(calculate(fd) == 0x89A1897F, "initial value 0");

        uint32_t polynomial = 0x814141AB;
        check(ioctl(fd, IOCTL_CRC__SET_POLYNOMIAL, &polynomial) == 0, "set polynomial");
        check(calculate(fd) == 0x3010BF7F, "polynomial 0x814141AB");

        uint32_t even = 0x04C11DB6;
        check(refused(fd, IOCTL_CRC__SET_POLYNOMIAL, &even), "even polynomial refused");
        check(refused(fd, IOCTL_CRC__SET_POLYNOMIAL, NULL), "polynomial NULL refused");
        check(refused(fd, IOCTL_CRC__SET_INITIAL_VALUE, NULL), "initial value NULL refused");
        check(calculate(fd) == 0x3010BF7F, "configuration after refused requests");

        /* default configuration */
        polynomial = 0x04C11DB7;
        initial = 0xFFFFFFFF;
        check(ioctl(fd, IOCTL_CRC__SET_POLYNOMIAL, &polynomial) == 0, "restore polynomial");
        check(ioctl(fd, IOCTL_CRC__SET_INITIAL_VALUE, &initial) == 0, "restore initial value");
        check(calculate(fd) == 0x0376E6E7, "restored configuration");

        fclose(f);

        return (global->failed == 0) ? EXIT_SUCCESS : EXIT_FAILURE;
}

/*==============================================================================
  End of file
==============================================================================*/
