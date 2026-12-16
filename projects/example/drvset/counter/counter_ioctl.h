/*==============================================================================
File    counter_ioctl.h

Author  Daniel Zorychta

Brief   COUNTER driver (example module of the project drvset).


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
@defgroup drv-counter COUNTER Driver

\section drv-counter-desc Description
Example module of the project drvset partition (driver built separately from the
kernel), configured by the configuration of drvset modules (config/app-drvset).
Each read returns the counter value and increments it by the configured step.

\section drv-counter-sup-arch Supported architectures
\li noarch

\subsection drv-counter-ddesc-init Driver initialization
@code
driver_init("COUNTER", 0, 0, "/dev/counter", NULL);
@endcode

\subsection drv-counter-ddesc-read Data read
Text: "<counter value>\n". The counter is incremented by __COUNTER_STEP__ after
each read from position 0.

@{
*/

#ifndef _COUNTER_IOCTL_H_
#define _COUNTER_IOCTL_H_

/*==============================================================================
  Include files
==============================================================================*/
#include "drivers/ioctl_macros.h"

#ifdef __cplusplus
extern "C" {
#endif

/*==============================================================================
  Exported macros
==============================================================================*/
/**
 * @brief  Set counter to start value (__COUNTER_START__).
 * @param  [WR] NULL
 * @return On success 0 is returned, otherwise -1.
 */
#define IOCTL_COUNTER__RESET _IO(COUNTER, 0x00)

#ifdef __cplusplus
}
#endif

#endif /* _COUNTER_IOCTL_H_ */
/**@}*/
/*==============================================================================
  End of file
==============================================================================*/
