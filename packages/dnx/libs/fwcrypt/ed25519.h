/*==============================================================================
File    ed25519.h

Author  Daniel Zorychta

Brief   Ed25519 signature verification (RFC 8032), based on TweetNaCl.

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

#ifndef _ED25519_H_
#define _ED25519_H_

/*==============================================================================
  Include files
==============================================================================*/
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*==============================================================================
  Exported macros
==============================================================================*/
/** Size of public key. */
#define ED25519_PUBLIC_KEY_SIZE 32

/** Size of signature. */
#define ED25519_SIGNATURE_SIZE 64

/*==============================================================================
  Exported object types
==============================================================================*/

/*==============================================================================
  Exported objects
==============================================================================*/

/*==============================================================================
  Exported functions
==============================================================================*/
/**
 * @brief  Verify Ed25519 signature (pure Ed25519, RFC 8032, the same as
 *         `openssl pkeyutl -verify -rawin`). Function allocates about 2.5 KiB
 *         of heap and uses about 2 KiB of stack. Signature with S >= L is
 *         rejected (no malleability).
 *
 * @param  sig          signature (64 bytes)
 * @param  msg          message
 * @param  len          message length
 * @param  pub          public key (32 bytes)
 *
 * @return 0 when signature is valid, EACCES when signature is not valid,
 *         ENOMEM when there is no free memory.
 */
extern int ed25519_verify(const uint8_t sig[ED25519_SIGNATURE_SIZE], const uint8_t *msg, size_t len,
        const uint8_t pub[ED25519_PUBLIC_KEY_SIZE]);

#ifdef __cplusplus
}
#endif

#endif /* _ED25519_H_ */
/*==============================================================================
  End of file
==============================================================================*/
