/*==============================================================================
@file    errno.h

@author  Daniel Zorychta

@brief   Error codes.

        MIT License

        Copyright (C) 2025 Daniel Zorychta <daniel.zorychta@gmail.com>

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
\defgroup errno-h <errno.h>

The file provides all error codes.

*/
/**@{*/

/*==============================================================================
  Include files
==============================================================================*/

/*==============================================================================
  Exported macros
==============================================================================*/
#define ESUCC            0      //!< Success
#define EPERM            1      //!< Operation not permitted
#define ENOENT           2      //!< No such file or directory
#define ESRCH            3      //!< No such process
#define EIO              4      //!< I/O error
#define ENXIO            5      //!< No such device or address
#define E2BIG            6      //!< Argument list too long
#define ENOEXEC          7      //!< Execute format error
#define EAGAIN           8      //!< Try again
#define ENOMEM           9      //!< Out of memory
#define EACCES          10      //!< Permission denied
#define EFAULT          11      //!< Bad address
#define EBUSY           12      //!< Device or resource busy
#define EEXIST          13      //!< File exists
#define ENODEV          14      //!< No such device
#define ENOTDIR         15      //!< Not a directory
#define EISDIR          16      //!< Is a directory
#define EINVAL          17      //!< Invalid argument
#define EMFILE          18      //!< Too many open files
#define EFBIG           19      //!< File too large
#define ENOSPC          20      //!< No space left on device
#define ESPIPE          21      //!< Illegal seek
#define EROFS           22      //!< Read-only file system
#define EDOM            23      //!< Math argument out of domain of function
#define ERANGE          24      //!< Math result not representable
#define EILSEQ          25      //!< Illegal byte sequence
#define ENAMETOOLONG    26      //!< File name too long
#define ENOTEMPTY       27      //!< Directory not empty
#define EBADRQC         28      //!< Invalid request code
#define ETIME           29      //!< Timer expired
#define ENONET          30      //!< Machine is not on the network
#define EUSERS          31      //!< Too many users
#define EADDRINUSE      32      //!< Address already in use
#define ENOMEDIUM       33      //!< No medium found
#define EMEDIUMTYPE     34      //!< Wrong medium type
#define ECANCELED       35      //!< Operation Canceled
#define ENOTSUP         36      //!< Not supported
#define ENOSYS          37      //!< Function not implemented
#define ECONNABORTED    38      //!< Connection aborted (POSIX.1)
#define ECONNREFUSED    39      //!< Connection refused (POSIX.1)
#define ECONNRESET      40      //!< Connection reset (POSIX.1)
#define EISCONN         41      //!< Socket is connected (POSIX.1)
#define EALREADY        42      //!< Connection already in progress
#define EBADF           43      //!< Bad file descriptor
#define EPIPE           44      //!< Broken pipe
#define ENOTCONN        45      //!< Socket is not connected (POSIX.1)
#define EXDEV           46      //!< Cross-device link
#define ENOPROTOOPT     47      //!< Protocol not available (socket option)
#ifndef DOXYGEN
#define _ENUMBER        48      //!< total supported errors
#endif
#define __ELASTERROR    2000    /* Users can add values starting here */

/*==============================================================================
  Exported object types
==============================================================================*/
typedef int error_t;

/*==============================================================================
  Exported objects
==============================================================================*/
#define errno           (*_libc_errno_get())

/*==============================================================================
  Exported functions
==============================================================================*/
#ifdef __cplusplus
extern "C" {
#endif
extern int *_libc_errno_get(void);
#ifdef __cplusplus
}
#endif

/*==============================================================================
  Exported inline functions
==============================================================================*/

/**@}*/
/*==============================================================================
  End of file
==============================================================================*/
