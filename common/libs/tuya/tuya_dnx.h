/*==============================================================================
File    tuya_dnx.h

Author  Daniel Zorychta

Brief   dnx RTOS glue of the tuya library: /dev/crypto, /dev/urandom and INET
        sockets.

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

/**
@defgroup _TUYA_DNX_H_ _TUYA_DNX_H_

Connects the tuya library to the dnx RTOS services.

@code
tuya_dnx_t dnx;
tuya_t    *t = malloc(sizeof(tuya_t));

if (tuya_dnx_open(&dnx, t, "inet", "192.168.0.112", "bf0123456789abcdefghij", "0123456789abcdef",
                  TUYA_VERSION_34, 3000) == TUYA_OK) {
        tuya_set_bool(t, 1, true);
}

tuya_dnx_close(&dnx);
@endcode
*/
/**@{*/

#pragma once

/*==============================================================================
  Include files
==============================================================================*/
#include <dnx/net.h>
#include "tuya.h"

#ifdef __cplusplus
extern "C" {
#endif

/*==============================================================================
  Exported object types
==============================================================================*/
/** Resources of the connection (no dynamic memory). */
typedef struct {
        int crypto_fd; /*!< /dev/crypto */
        int random_fd; /*!< /dev/urandom */
        SOCKET *sock;  /*!< TCP connection to the device */
} tuya_dnx_t;

/*==============================================================================
  Exported functions
==============================================================================*/
/**
 * @brief  Connect to the device and start the session.
 *
 * @param  d            resources (released by tuya_dnx_close(), also after an error)
 * @param  t            library context
 * @param  netname      name of the network (e.g. "inet")
 * @param  ip           IPv4 address of the device (dotted decimal)
 * @param  dev_id       device ID
 * @param  local_key    local key (16 characters)
 * @param  version      @ref TUYA_VERSION_33 or @ref TUYA_VERSION_34
 * @param  timeout_ms   timeout of the transport operations
 *
 * @return TUYA_OK or an error (TUYA_ERR_IO also when /dev/crypto or the network are not available).
 */
extern int tuya_dnx_open(tuya_dnx_t *d, tuya_t *t, const char *netname, const char *ip, const char *dev_id,
        const char *local_key, int version, unsigned timeout_ms);

/**
 * @brief  Close the connection and release the resources.
 *
 * @param  d            resources
 */
extern void tuya_dnx_close(tuya_dnx_t *d);

#ifdef __cplusplus
}
#endif

/**@}*/
/*==============================================================================
  End of file
==============================================================================*/
