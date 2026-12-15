/*==============================================================================
@file   initsys.h

@author Daniel Zorychta

@brief  Client of the service manager (initsys).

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
#include <string.h>
#include <errno.h>
#include <dnx/net.h>

#ifdef __cplusplus
extern "C" {
#endif

/*==============================================================================
  Exported macros
==============================================================================*/
/** control socket of the service manager */
#define INITSYS_SOCKET_PATH "/run/init.sock"

/** network used by control socket */
#define INITSYS_NETWORK "unix"

/** last line of successful reply, error reply ends by line "ERR <message>" */
#define INITSYS_REPLY_OK "OK"

/** results of initsys_request() */
#define INITSYS_OK         0
#define INITSYS_ERROR      1
#define INITSYS_NO_MANAGER -1

/*==============================================================================
  Exported functions
==============================================================================*/
//==============================================================================
/**
 * @brief  Function sends request to the service manager and prints reply.
 *
 * @param  request      request line: "<command> [unit]"
 * @param  out          stream of reply text
 *
 * @return INITSYS_OK on success, INITSYS_ERROR when request failed (message is
 *         printed), INITSYS_NO_MANAGER when service manager is not running.
 */
//==============================================================================
static inline int initsys_request(const char *request, FILE *out)
{
        SOCKET *sock = socket_open(INITSYS_NETWORK, NET_SOCKET_TYPE__STREAM, 0);
        if (!sock) {
                return INITSYS_NO_MANAGER;
        }

        NET_UDS_sockaddr_t addr;
        memset(&addr, 0, sizeof(addr));
        strncpy(addr.path, INITSYS_SOCKET_PATH, sizeof(addr.path) - 1);

        if (socket_connect(sock, (const NET_generic_sockaddr_t *)&addr, sizeof(addr)) != 0) {
                socket_close(sock);
                return INITSYS_NO_MANAGER;
        }

        char line[192]; // request and lines of reply (longer lines are truncated)
        snprintf(line, sizeof(line), "%s\n", request);

        int result = INITSYS_ERROR;

        if (socket_write(sock, line, strlen(line)) > 0) {
                size_t len = 0;

                // reply is printed line by line, status line is the last one
                char c;
                while (socket_read(sock, &c, 1) == 1) {
                        if (c != '\n') {
                                if (len < sizeof(line) - 1) {
                                        line[len++] = c;
                                }
                                continue;
                        }

                        line[len] = '\0';
                        len = 0;

                        if (strcmp(line, INITSYS_REPLY_OK) == 0) {
                                result = INITSYS_OK;
                                break;
                        } else if (strncmp(line, "ERR ", 4) == 0) {
                                fprintf(stderr, "%s\n", line + 4);
                                break;
                        } else {
                                fprintf(out, "%s\n", line);
                        }
                }
        }

        socket_close(sock);

        return result;
}

#ifdef __cplusplus
}
#endif

/*==============================================================================
  End of file
==============================================================================*/
