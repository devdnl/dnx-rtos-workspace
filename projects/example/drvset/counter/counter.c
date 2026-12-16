/*==============================================================================
File    counter.c

Author  Daniel Zorychta

Brief   COUNTER driver: example module of the project drvset partition
        configured by the configuration of drvset modules (config/app-drvset).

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
 * The driver is written in the same way as drivers of the kernel: it uses
 * only public kernel API (kernel/sysapi.h, drivers/driver.h). Kernel
 * functions are called through the kernel symbol table, so printk() or
 * sys_strfmt() do not increase the driver size. The interrupt handler is
 * registered as shared handler (DRV_IRQ_SHARED()), so other drivers of the
 * partition can use the same interrupt. Exclusive handler would have the name
 * of the kernel vector table (CRS_IRQHandler).
 */

/*==============================================================================
  Include files
==============================================================================*/
#include "drivers/driver.h"
#include "counter_ioctl.h"

/*==============================================================================
  Local macros
==============================================================================*/
/*
 * Flags of config/app-drvset/counter_flags.h: config.h of drvset modules is
 * included by the compiler (after config.h of the kernel), no include needed.
 */
#if !defined(__COUNTER_START__) || !defined(__COUNTER_STEP__)
#error "COUNTER: configuration of drvset modules is not used (DRVSET_CONFIG_DIR)"
#endif

/*==============================================================================
  Local object types
==============================================================================*/
typedef struct {
        u32_t value;
} counter_t;

/*==============================================================================
  Local objects
==============================================================================*/
MODULE_NAME(COUNTER);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief Initialize device.
 *
 * @param[out]  device_handle   device allocated memory
 * @param[in ]  major           major device number
 * @param[in ]  minor           minor device number
 * @param[in ]  config          optional module configuration
 *
 * @return One of errno value (errno.h)
 */
//==============================================================================
API_MOD_INIT(COUNTER, void **device_handle, u8_t major, u8_t minor, const char *config)
{
        UNUSED_ARG1(config);

        if ((major != 0) || (minor != 0)) {
                return ENODEV;
        }

        int err = sys_zalloc(sizeof(counter_t), device_handle);
        if (!err) {
                counter_t *hdl = *device_handle;
                hdl->value = __COUNTER_START__;
        }

        return err;
}

//==============================================================================
/**
 * @brief Release device.
 *
 * @param[in ]  device_handle   device allocated memory
 *
 * @return One of errno value (errno.h)
 */
//==============================================================================
API_MOD_RELEASE(COUNTER, void *device_handle)
{
        return sys_free(&device_handle);
}

//==============================================================================
/**
 * @brief Open device.
 *
 * @param[in ]  device_handle   device allocated memory
 * @param[in ]  flags           file operation flags (O_RDONLY, O_WRONLY, O_RDWR)
 *
 * @return One of errno value (errno.h)
 */
//==============================================================================
API_MOD_OPEN(COUNTER, void *device_handle, u32_t flags)
{
        UNUSED_ARG2(device_handle, flags);
        return ESUCC;
}

//==============================================================================
/**
 * @brief Close device.
 *
 * @param[in ]  device_handle   device allocated memory
 * @param[in ]  force           device force close (true)
 *
 * @return One of errno value (errno.h)
 */
//==============================================================================
API_MOD_CLOSE(COUNTER, void *device_handle, bool force)
{
        UNUSED_ARG2(device_handle, force);
        return ESUCC;
}

//==============================================================================
/**
 * @brief Write data to device.
 *
 * @param[in ]          device_handle           device allocated memory
 * @param[in ]          src                     data source
 * @param[in ]          count                   number of bytes to write
 * @param[in ][out]    *fpos                    file position
 * @param[out]         *wrcnt                   number of written bytes
 * @param[in ]          fattr                   file attributes
 *
 * @return One of errno value (errno.h)
 */
//==============================================================================
API_MOD_WRITE(COUNTER, void *device_handle, const u8_t *src, size_t count, fpos_t *fpos, size_t *wrcnt,
              struct vfs_fattr fattr)
{
        UNUSED_ARG6(device_handle, src, count, fpos, wrcnt, fattr);
        return EPERM;
}

//==============================================================================
/**
 * @brief Read data from device.
 *
 * @param[in ]          device_handle           device allocated memory
 * @param[out]          dst                     data destination
 * @param[in ]          count                   number of bytes to read
 * @param[in ][out]    *fpos                    file position
 * @param[out]         *rdcnt                   number of read bytes
 * @param[in ]          fattr                   file attributes
 *
 * @return One of errno value (errno.h)
 */
//==============================================================================
API_MOD_READ(COUNTER, void *device_handle, u8_t *dst, size_t count, fpos_t *fpos, size_t *rdcnt,
             struct vfs_fattr fattr)
{
        UNUSED_ARG1(fattr);

        counter_t *hdl = device_handle;

        char text[16];
        size_t len = sys_strfmt(text, sizeof(text), "%u\n", (uint)hdl->value);
        size_t pos = (size_t)*fpos;
        size_t n   = 0;

        if (pos < len) {
                n = min(count, len - pos);
                memcpy(dst, &text[pos], n);
                *fpos += n;

                if (pos == 0) {
                        hdl->value += __COUNTER_STEP__;
                }
        }

        *rdcnt = n;

        return ESUCC;
}

//==============================================================================
/**
 * @brief IO control.
 *
 * @param[in ]          device_handle           device allocated memory
 * @param[in ]          request                 request
 * @param[in ][out]    *arg                     request's argument
 *
 * @return One of errno value (errno.h)
 */
//==============================================================================
API_MOD_IOCTL(COUNTER, void *device_handle, int request, void *arg)
{
        UNUSED_ARG1(arg);

        counter_t *hdl = device_handle;

        switch (request) {
        case IOCTL_COUNTER__RESET:
                hdl->value = __COUNTER_START__;
                return ESUCC;

        default:
                return EBADRQC;
        }
}

//==============================================================================
/**
 * @brief Flush device.
 *
 * @param[in ]          device_handle           device allocated memory
 *
 * @return One of errno value (errno.h)
 */
//==============================================================================
API_MOD_FLUSH(COUNTER, void *device_handle)
{
        UNUSED_ARG1(device_handle);
        return ESUCC;
}

//==============================================================================
/**
 * @brief Device information.
 *
 * @param[in ]          device_handle           device allocated memory
 * @param[out]          device_stat             device status
 *
 * @return One of errno value (errno.h)
 */
//==============================================================================
API_MOD_STAT(COUNTER, void *device_handle, struct vfs_dev_stat *device_stat)
{
        UNUSED_ARG1(device_handle);
        device_stat->st_size = 0;
        return ESUCC;
}

/*==============================================================================
  End of file
==============================================================================*/
