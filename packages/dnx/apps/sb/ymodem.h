/*==============================================================================
File    ymodem.h

Author  Daniel Zorychta

Brief   Common part of programs sb and rb (XMODEM/YMODEM file transfer):
        port (terminal of the program or serial device), byte reception with
        timeout, constants of the protocol.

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

#pragma once

/*==============================================================================
  Include files
==============================================================================*/
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <dnx/misc.h>
#include <dnx/os.h>
#include <dnx/thread.h>
#include <crc.h>

/*==============================================================================
  Exported macros
==============================================================================*/
#define YM_SOH 0x01 //!< 128 byte block
#define YM_STX 0x02 //!< 1024 byte block
#define YM_EOT 0x04 //!< end of file
#define YM_ACK 0x06
#define YM_NAK 0x15
#define YM_CAN 0x18 //!< cancel (two in a row)
#define YM_CRC 'C'  //!< receiver requests CRC mode
#define YM_SUB 0x1A //!< padding of the last block

#define YM_RETRIES    10
#define YM_POLL_MS    2
#define YM_RXBUF_SIZE 64

/*==============================================================================
  Exported object types
==============================================================================*/
/** Port of transfer. */
typedef struct {
        int fd_in;  //!< read descriptor
        int fd_out; //!< write descriptor
        bool own;   //!< device opened by program
        bool raw;   //!< terminal switched to raw mode
        u8_t rx[YM_RXBUF_SIZE];
        u8_t rx_pos;
        u8_t rx_len;
} ym_port_t;

/*==============================================================================
  Exported inline functions
==============================================================================*/
//==============================================================================
/**
 * @brief  Open port: device or terminal of the program (stdin/stdout).
 *
 * @param  port         port
 * @param  dev          device path (NULL: stdin/stdout)
 *
 * @return true on success.
 */
//==============================================================================
static inline bool ym_open(ym_port_t *port, const char *dev)
{
        memset(port, 0, sizeof(*port));

        if (dev) {
                port->fd_in = open(dev, O_RDWR);
                if (port->fd_in < 0) {
                        return false;
                }
                port->fd_out = port->fd_in;
                port->own = true;
        } else {
                port->fd_in = fileno(stdin);
                port->fd_out = fileno(stdout);
        }

        /* terminal: no echo, no line editing (serial device: not a terminal) */
        port->raw = ioctl(port->fd_in, IOCTL_TTY__RAW_MODE_ON) == 0;

        ioctl(port->fd_in, IOCTL_VFS__NON_BLOCKING_RD_MODE);

        return true;
}

//==============================================================================
/**
 * @brief  Close port.
 *
 * @param  port         port
 */
//==============================================================================
static inline void ym_close(ym_port_t *port)
{
        ioctl(port->fd_in, IOCTL_VFS__DEFAULT_RD_MODE);

        if (port->raw) {
                ioctl(port->fd_in, IOCTL_TTY__RAW_MODE_OFF);
        }

        if (port->own) {
                close(port->fd_in);
        }
}

//==============================================================================
/**
 * @brief  Receive byte.
 *
 * @param  port         port
 * @param  timeout_ms   timeout
 *
 * @return Byte or -1 on timeout (or termination request).
 */
//==============================================================================
static inline int ym_getc(ym_port_t *port, u32_t timeout_ms)
{
        if (port->rx_pos < port->rx_len) {
                return port->rx[port->rx_pos++];
        }

        u32_t t0 = get_uptime_ms();

        for (;;) {
                ssize_t n = read(port->fd_in, port->rx, sizeof(port->rx));
                if (n > 0) {
                        port->rx_len = n;
                        port->rx_pos = 1;
                        return port->rx[0];
                }

                if (((u32_t)get_uptime_ms() - t0) >= timeout_ms) {
                        return -1;
                }

                if (process_is_terminate_requested()) {
                        return -1;
                }

                msleep(YM_POLL_MS);
        }
}

//==============================================================================
/**
 * @brief  Receive buffer.
 *
 * @param  port         port
 * @param  buf          buffer
 * @param  len          number of bytes
 * @param  timeout_ms   timeout of each byte
 *
 * @return true when all bytes are received.
 */
//==============================================================================
static inline bool ym_read(ym_port_t *port, u8_t *buf, size_t len, u32_t timeout_ms)
{
        while (len) {
                /* bytes of the buffer are copied at once */
                if (port->rx_pos < port->rx_len) {
                        size_t n = min(len, (size_t)(port->rx_len - port->rx_pos));
                        memcpy(buf, &port->rx[port->rx_pos], n);
                        port->rx_pos += n;
                        buf += n;
                        len -= n;
                        continue;
                }

                int c = ym_getc(port, timeout_ms);
                if (c < 0) {
                        return false;
                }
                *buf++ = c;
                len--;
        }

        return true;
}

//==============================================================================
/**
 * @brief  Drop received bytes until line is quiet.
 *
 * @param  port         port
 * @param  quiet_ms     time without received bytes
 */
//==============================================================================
static inline void ym_purge(ym_port_t *port, u32_t quiet_ms)
{
        port->rx_pos = port->rx_len = 0;
        while (ym_getc(port, quiet_ms) >= 0) {
                port->rx_pos = port->rx_len = 0;
        }
}

//==============================================================================
/**
 * @brief  Send buffer.
 *
 * @param  port         port
 * @param  buf          data
 * @param  len          number of bytes
 *
 * @return true on success.
 */
//==============================================================================
static inline bool ym_write(ym_port_t *port, const void *buf, size_t len)
{
        const u8_t *p = buf;
        while (len) {
                ssize_t n = write(port->fd_out, p, len);
                if (n <= 0) {
                        return false;
                }
                p += n;
                len -= n;
        }
        return true;
}

//==============================================================================
/**
 * @brief  Send byte.
 *
 * @param  port         port
 * @param  c            byte
 *
 * @return true on success.
 */
//==============================================================================
static inline bool ym_putc(ym_port_t *port, u8_t c)
{
        return ym_write(port, &c, 1);
}

//==============================================================================
/**
 * @brief  Cancel transfer (CAN sequence).
 *
 * @param  port         port
 */
//==============================================================================
static inline void ym_cancel(ym_port_t *port)
{
        static const u8_t CANCEL[] = {YM_CAN, YM_CAN, YM_CAN, YM_CAN, YM_CAN, 8, 8, 8, 8, 8};
        ym_write(port, CANCEL, sizeof(CANCEL));
}

//==============================================================================
/**
 * @brief  CRC of XMODEM (CCITT polynomial 0x1021, initial value 0).
 *
 * @param  buf          data
 * @param  len          length
 *
 * @return CRC.
 */
//==============================================================================
static inline u16_t ym_crc(const void *buf, size_t len)
{
        return crc16_udpate_ccitt(buf, len, 0);
}

/*==============================================================================
  End of file
==============================================================================*/
