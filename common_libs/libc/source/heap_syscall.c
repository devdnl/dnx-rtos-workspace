/*==============================================================================
File    heap_syscall.c

Author  Daniel Zorychta

Brief   Heap of program implemented directly by system calls: each block is
        allocated by the system (__LIBC_HEAP_ALGORITHM__ is 0). Blocks not
        released by program are released by the system at process exit.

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
#include "heap.h"
#include <dnx/misc.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>

#if __LIBC_HEAP_ALGORITHM__ == 0

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define HEAP_ALIGN sizeof(int)

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
struct _libc_heap {
        u8_t unused;
};

/** Header of block, placed directly before data of block. */
typedef struct {
        void *raw;   //!< block returned by system
        size_t size; //!< size requested by program
} header_t;

/*==============================================================================
  Local object definitions
==============================================================================*/
/* heap has no state, the same object is used by all programs */
static const struct _libc_heap HEAP;

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  Create new heap.
 *
 * @param  alloc_block_size     not used
 *
 * @return Heap instance.
 */
//==============================================================================
_libc_heap_t *_libc_heap_new(size_t alloc_block_size)
{
        UNUSED_ARG1(alloc_block_size);
        return (_libc_heap_t *)&HEAP;
}

//==============================================================================
/**
 * @brief  Delete heap instance. Blocks are released by the system at process
 *         exit.
 *
 * @param  heap         heap instance
 *
 * @return NULL.
 */
//==============================================================================
_libc_heap_t *_libc_heap_delete(_libc_heap_t *heap)
{
        UNUSED_ARG1(heap);
        return NULL;
}

//==============================================================================
/**
 * @brief  Allocate memory block aligned to selected boundary.
 *
 * @param  heap         heap instance
 * @param  size         block size to allocate
 * @param  align        alignment (power of 2)
 *
 * @return On success pointer to block, otherwise NULL.
 */
//==============================================================================
void *_libc_heap_malloc_aligned(_libc_heap_t *heap, size_t size, size_t align)
{
        if (not heap or not size or (align & (align - 1))) {
                return NULL;
        }

        align = max(align, HEAP_ALIGN);

        /* guard against block size calculation overflow */
        if ((size > (SIZE_MAX / 4)) or (align > (SIZE_MAX / 4))) {
                return NULL;
        }

        /* system returns block aligned to HEAP_ALIGN */
        size_t raw_size = sizeof(header_t) + size + (align - HEAP_ALIGN);
        void *raw = NULL;

        if (_libc_syscall(_LIBC_SYS_MALLOC, &raw_size, &raw) != 0) {
                return NULL;
        }

        uintptr_t data = ((uintptr_t)raw + sizeof(header_t) + align - 1) & ~((uintptr_t)align - 1);

        header_t *header = (header_t *)data - 1;
        header->raw = raw;
        header->size = size;

        return (void *)data;
}

//==============================================================================
/**
 * @brief  Allocate memory block.
 *
 * @param  heap         heap instance
 * @param  size         block size to allocate
 *
 * @return On success pointer to block, otherwise NULL.
 */
//==============================================================================
void *_libc_heap_malloc(_libc_heap_t *heap, size_t size)
{
        return _libc_heap_malloc_aligned(heap, size, HEAP_ALIGN);
}

//==============================================================================
/**
 * @brief  Free memory block. Incorrect pointer is detected by the system.
 *
 * @param  heap         heap instance
 * @param  ptr          pointer
 *
 * @return NULL.
 */
//==============================================================================
void *_libc_heap_free(_libc_heap_t *heap, void *ptr)
{
        if (heap and ptr) {
                header_t *header = (header_t *)ptr - 1;
                _libc_syscall(_LIBC_SYS_FREE, header->raw);
        }

        return NULL;
}

//==============================================================================
/**
 * @brief  Change size of memory block without moving it. Not supported: block
 *         is allocated by the system.
 *
 * @param  heap         heap instance
 * @param  ptr          memory block
 * @param  size         new block size
 *
 * @return Always false.
 */
//==============================================================================
bool _libc_heap_resize(_libc_heap_t *heap, void *ptr, size_t size)
{
        (void)heap;
        (void)ptr;
        (void)size;

        return false;
}

//==============================================================================
/**
 * @brief  Get block size.
 *
 * @param  heap         heap instance
 * @param  ptr          block to examine
 *
 * @return Block size.
 */
//==============================================================================
size_t _libc_heap_get_block_size(_libc_heap_t *heap, void *ptr)
{
        return (heap and ptr) ? ((header_t *)ptr - 1)->size : 0;
}

//==============================================================================
/**
 * @brief  Get free heap space. Not tracked: program has no own heap.
 *
 * @param  heap         heap instance
 *
 * @return Always 0.
 */
//==============================================================================
size_t _libc_heap_get_free(_libc_heap_t *heap)
{
        UNUSED_ARG1(heap);
        return 0;
}

//==============================================================================
/**
 * @brief  Get used heap space. Not tracked: program has no own heap.
 *
 * @param  heap         heap instance
 *
 * @return Always 0.
 */
//==============================================================================
size_t _libc_heap_get_used(_libc_heap_t *heap)
{
        UNUSED_ARG1(heap);
        return 0;
}

//==============================================================================
/**
 * @brief  Get heap size. Not tracked: program has no own heap.
 *
 * @param  heap         heap instance
 *
 * @return Always 0.
 */
//==============================================================================
size_t _libc_heap_get_size(_libc_heap_t *heap)
{
        UNUSED_ARG1(heap);
        return 0;
}

//==============================================================================
/**
 * @brief  Check heap consistency. Program has no own heap to check.
 *
 * @param  heap         heap instance
 *
 * @return True if heap exists.
 */
//==============================================================================
bool _libc_heap_is_consistent(_libc_heap_t *heap)
{
        return heap != NULL;
}

//==============================================================================
/**
 * @brief  Set heap allocation size. Not used: each block is allocated by the
 *         system.
 *
 * @param  heap                 heap instance
 * @param  alloc_block_size     not used
 *
 * @return One of errno value.
 */
//==============================================================================
int _libc_heap_set_allocation_size(_libc_heap_t *heap, size_t alloc_block_size)
{
        UNUSED_ARG1(alloc_block_size);
        return heap ? 0 : EINVAL;
}

//==============================================================================
/**
 * @brief  Return unused memory of heap to the system. Nothing to do: memory
 *         blocks are released immediately.
 *
 * @param  heap         heap instance
 */
//==============================================================================
void _libc_heap_trim(_libc_heap_t *heap)
{
        UNUSED_ARG1(heap);
}

#endif /* __LIBC_HEAP_ALGORITHM__ == 0 */

/*==============================================================================
  End of file
==============================================================================*/
