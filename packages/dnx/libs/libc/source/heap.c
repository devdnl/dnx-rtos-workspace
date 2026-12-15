/*==============================================================================
@file   heap.c

@author Daniel Zorychta

@brief  This file support dynamic memory management.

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
/*
* Copyright (c) 2001-2004 Swedish Institute of Computer Science.
* All rights reserved.
*
* Redistribution and use in source and binary forms, with or without modification,
* are permitted provided that the following conditions are met:
*
* 1. Redistributions of source code must retain the above copyright notice,
*    this list of conditions and the following disclaimer.
* 2. Redistributions in binary form must reproduce the above copyright notice,
*    this list of conditions and the following disclaimer in the documentation
*    and/or other materials provided with the distribution.
* 3. The name of the author may not be used to endorse or promote products
*    derived from this software without specific prior written permission.
*
* THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR IMPLIED
* WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
* MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT
* SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
* EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT
* OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
* INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
* CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING
* IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY
* OF SUCH DAMAGE.
*
* This file is part of the lwIP TCP/IP stack.
*
* Author: Adam Dunkels <adam@sics.se>
*         Simon Goldschmidt
*
==============================================================================*/

#pragma GCC optimize("Ofast")

/*==============================================================================
  Include files
==============================================================================*/
#include "heap.h"
#include "atomic.h"
#include <stdio.h>
#include <dnx/misc.h>
#include <stdatomic.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>

#if __LIBC_HEAP_ALGORITHM__ == 1

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define HEAP_OVERFLOW_CHECK     __LIBC_HEAP_OVERFLOW_CHECK__
#define HEAP_SANITY_CHECK       __LIBC_HEAP_SANITY_CHECK__
#define HEAP_OVF_REGION_SIZE    __LIBC_HEAP_OVF_REGION_SIZE__
#define HEAP_EMPTY_REGION_VALUE __LIBC_HEAP_EMPTY_REGION_VALUE__

#ifndef __LIBC_HEAP_LARGE_BLOCK_SIZE__
#define __LIBC_HEAP_LARGE_BLOCK_SIZE__ 0
#endif

#define HEAP_ALIGN      sizeof(int)
#define HEAP_BLOCK_SIZE 4

/**
 * Calculate memory size for an aligned buffer - returns the next highest
 * multiple of MEM_ALIGNMENT (e.g. MEM_ALIGN_SIZE(3) and
 * MEM_ALIGN_SIZE(4) will both yield 4 for MEM_ALIGNMENT == 4).
 */
#define MEM_ALIGN_SIZE(size) (((size) + HEAP_ALIGN - 1) & ~(HEAP_ALIGN - 1))

/** some alignment macros: we define them here for better source code layout */
#define BLOCK_MIN_SIZE_ALIGNED MEM_ALIGN_SIZE(HEAP_BLOCK_SIZE)
#define SIZEOF_STRUCT_MEM      MEM_ALIGN_SIZE(sizeof(struct mem))

#if HEAP_OVERFLOW_CHECK
#define MEM_SANITY_REGION_BEFORE_ALIGNED HEAP_OVF_REGION_SIZE
#define MEM_SANITY_REGION_AFTER_ALIGNED  HEAP_OVF_REGION_SIZE
#else
#define MEM_SANITY_REGION_BEFORE_ALIGNED 0
#define MEM_SANITY_REGION_AFTER_ALIGNED  0
#endif

#define MEM_SANITY_OFFSET MEM_SANITY_REGION_BEFORE_ALIGNED

#define HEAP_ASSERT(_cond, _msg, _fail_var) \
        if (!(_cond)) {                     \
                _fail_var = true;           \
                printf(_msg);               \
        }

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
typedef struct mem_heap {
        struct mem_heap *next;
        struct mem *ram_end;
        struct mem volatile *lfree;
        size_t size;
        size_t used;
        bool large; //!< memory heap of single large block
        uint_aligned8_t ram_start[];
} mem_heap_t;

struct _libc_heap {
        atomic_flag futex;
        mem_heap_t *mem;
        mem_heap_t *spare; //!< empty memory heap not returned to the system
        size_t alloc_block_size;
};

/**
 * The heap is made up as a list of structs of this type.
 * This does not have to be aligned since for getting its size,
 * we only use the macro SIZEOF_STRUCT_MEM, which automatically alignes.
 */
struct mem {
        size_t next; /**< index (-> ram[next]) of the next struct      */
        size_t prev; /**< index (-> ram[prev]) of the previous struct  */
        u8_t used;   /**< 1: this area is used; 0: this area is unused */
#if HEAP_OVERFLOW_CHECK
        size_t user_size; /**< user size used in overflow check */
#endif
};

/*==============================================================================
  Local function prototypes
==============================================================================*/
static void plug_holes(mem_heap_t *heap, struct mem *mem);
static bool mem_heap_check_consistency(mem_heap_t *heap);

/*==============================================================================
  Local object definitions
==============================================================================*/

/*==============================================================================
  Exported object definitions
==============================================================================*/

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  Immediate abort running program.
 */
//==============================================================================
static void abort_now(void)
{
        _libc_syscall(_LIBC_SYS_PROCESSABORT);
}

//==============================================================================
/**
 * @brief  Memory allocate syscall.
 *
 * @param  size         block size
 *
 * @return Pointer to memory or NULL.
 */
//==============================================================================
static void *sys_malloc(size_t size)
{
        void *mem;
        int err = _libc_syscall(_LIBC_SYS_MALLOC, &size, &mem);
        return err ? NULL : mem;
}

//==============================================================================
/**
 * @brief  Memory allocate syscall.
 *
 * @param  size         block size
 *
 * @return Pointer to memory or NULL.
 */
//==============================================================================
static void *sys_zalloc(size_t size)
{
        void *mem;
        int err = _libc_syscall(_LIBC_SYS_ZALLOC, &size, &mem);
        return err ? NULL : mem;
}

//==============================================================================
/**
 * @brief  Memory free syscall.
 *
 * @param  ptr          memory block
 */
//==============================================================================
static void sys_free(void *ptr)
{
        _libc_syscall(_LIBC_SYS_FREE, ptr);
}

//==============================================================================
/**
 * @brief  Protect heap access.
 *
 * @param  heap         heap instance
 */
//==============================================================================
static void protect(_libc_heap_t *heap)
{
        while (_libc_atomic_flag_test_and_set(&heap->futex)) {
                msleep(0);
        }
}

//==============================================================================
/**
 * @brief  Unprotect heap access.
 *
 * @param  heap         heap instance
 */
//==============================================================================
static void unprotect(_libc_heap_t *heap)
{
        atomic_flag_clear_explicit(&heap->futex, memory_order_release);
}

//==============================================================================
/**
 * @brief  Function convert heap pointer to block representation.
 *
 * @param  heap         heap instance
 * @param  ptr          pointer to convert
 *
 * @return Pointer to block.
 */
//==============================================================================
static struct mem *ptr_to_mem(mem_heap_t *heap, size_t ptr)
{
        return (struct mem *)(void *)&heap->ram_start[ptr];
}

//==============================================================================
/**
 * @brief  Function convert block representation to heap pointer.
 *
 * @param  heap         heap instance
 * @param  mem          block representation
 *
 * @return Heap pointer.
 */
//==============================================================================
static size_t mem_to_ptr(mem_heap_t *heap, volatile void *mem)
{
        return (size_t)((u8_t *)mem - heap->ram_start);
}

//==============================================================================
/**
 * @brief  "Plug holes" by combining adjacent empty struct mems.
 *         After this function is through, there should not exist
 *         one empty struct mem pointing to another empty struct mem.
 *         This assumes access to the heap is protected by the calling function
 *         already.
 *
 * @param  heap       heap object
 * @param  mem        this points to a struct mem which just has been freed
 */
//==============================================================================
static void plug_holes(mem_heap_t *heap, struct mem *mem)
{
        /* plug hole forward */
        struct mem *nmem = ptr_to_mem(heap, mem->next);

        if (mem != nmem && nmem->used == 0 && (u8_t *)nmem != (u8_t *)heap->ram_end) {
                /* if mem->next is unused and not end of ram, combine mem and mem->next */
                if (heap->lfree == nmem) {
                        heap->lfree = mem;
                }

                mem->next = nmem->next;
                if (nmem->next != heap->size) {
                        ptr_to_mem(heap, nmem->next)->prev = mem_to_ptr(heap, mem);
                }

#if HEAP_OVERFLOW_CHECK
                memset(nmem, HEAP_EMPTY_REGION_VALUE, MEM_ALIGN_SIZE(sizeof(*nmem)));
#endif
        }

        /* plug hole backward */
        struct mem *pmem = ptr_to_mem(heap, mem->prev);

        if (pmem != mem && pmem->used == 0) {
                /* if mem->prev is unused, combine mem and mem->prev */
                if (heap->lfree == mem) {
                        heap->lfree = pmem;
                }

                pmem->next = mem->next;
                if (mem->next != heap->size) {
                        ptr_to_mem(heap, mem->next)->prev = mem_to_ptr(heap, pmem);
                }

#if HEAP_OVERFLOW_CHECK
                memset(mem, HEAP_EMPTY_REGION_VALUE, MEM_ALIGN_SIZE(sizeof(*mem)));
#endif
        }
}

//==============================================================================
/**
 * @brief  Function check if memory block representation is valid.
 *
 * @param  heap         heap instance
 * @param  mem          memory block representation
 *
 * @return 0: link invalid; 1: link valid.
 */
//==============================================================================
static int link_valid(mem_heap_t *heap, struct mem *mem)
{
        size_t rmem_idx = mem_to_ptr(heap, mem);
        struct mem *nmem = ptr_to_mem(heap, mem->next);
        struct mem *pmem = ptr_to_mem(heap, mem->prev);

        if ((mem->next > heap->size) || (mem->prev > heap->size) ||
                ((mem->prev != rmem_idx) && (pmem->next != rmem_idx)) ||
                ((nmem != heap->ram_end) && (nmem->prev != rmem_idx))) {

                return 0;

        } else {
                return 1;
        }
}

#if HEAP_OVERFLOW_CHECK
//==============================================================================
/**
 * @brief  Function check block overflow.
 *
 * @param  p            pointer to examine
 * @param  size         allocation size
 */
//==============================================================================
static void overflow_check_raw(void *p, size_t size)
{
        u8_t *m = (u8_t *)p - MEM_SANITY_REGION_BEFORE_ALIGNED;
        for (u16_t k = 0; k < MEM_SANITY_REGION_BEFORE_ALIGNED; k++) {
                if (m[k] != 0xFA) {
                        printf("HEAP: block underflow @ %p, pos %u\n", p, k);
                        abort_now();
                        break;
                }
        }

        m = (u8_t *)p + size;
        for (u16_t k = 0; k < MEM_SANITY_REGION_AFTER_ALIGNED; k++) {
                if (m[k] != 0xFB) {
                        printf("HEAP: block overflow @ %p, pos %u\n", p, k);
                        abort_now();
                        break;
                }
        }
}

//==============================================================================
/**
 * @brief  Function initialize overflow parameters.
 *
 * @param  p            block
 * @param  size         alloc size
 */
//==============================================================================
static void mem_overflow_init_raw(void *p, size_t size)
{
        u8_t *m = (u8_t *)p - MEM_SANITY_REGION_BEFORE_ALIGNED;
        memset(m, 0xFA, MEM_SANITY_REGION_BEFORE_ALIGNED);

        m = (u8_t *)p + size;
        memset(m, 0xFB, MEM_SANITY_REGION_AFTER_ALIGNED);
}
#endif

//==============================================================================
/**
 * @brief  Function initialize overflow parameters of memory block representation.
 *
 * @param  mem          memory block
 * @param  user_size    allocated size
 */
//==============================================================================
static void overflow_init_element(struct mem *mem, size_t user_size)
{
#if HEAP_OVERFLOW_CHECK
        void *p = (u8_t *)mem + SIZEOF_STRUCT_MEM + MEM_SANITY_OFFSET;
        mem->user_size = user_size;
        mem_overflow_init_raw(p, user_size);
#else
        (void)mem;
        (void)user_size;
#endif
}

//==============================================================================
/**
 * @brief  Function check if block overflow occurred.
 *
 * @param  mem          memory block
 */
//==============================================================================
static void overflow_check_element(struct mem *mem)
{
#if HEAP_OVERFLOW_CHECK
        void *p = (u8_t *)mem + SIZEOF_STRUCT_MEM + MEM_SANITY_OFFSET;
        overflow_check_raw(p, mem->user_size);
#else
        (void)mem;
#endif
}

//==============================================================================
/**
 * @brief  Create new memory heap.
 *
 * @param  size          memory size
 *
 * @return One of errno value.
 */
//==============================================================================
static mem_heap_t *mem_heap_new(size_t size)
{
        if (size == 0) {
                return NULL;
        }

        size = MEM_ALIGN_SIZE(size + (2 * (SIZEOF_STRUCT_MEM + MEM_SANITY_OFFSET)));

        mem_heap_t *heap = sys_zalloc(sizeof(*heap) + size);
        if (not heap) {
                return NULL;
        }

#if HEAP_OVERFLOW_CHECK
        memset(heap, HEAP_EMPTY_REGION_VALUE, sizeof(*heap) + size);
        memset(heap, 0, sizeof(*heap));
#endif

        heap->used = 0;
        heap->size = MEM_ALIGN_SIZE(size - SIZEOF_STRUCT_MEM - MEM_SANITY_OFFSET);

        struct mem *mem = (struct mem *)heap->ram_start;
        mem->next = heap->size;
        mem->prev = 0;
        mem->used = 0;

        heap->ram_end = ptr_to_mem(heap, heap->size);
        heap->ram_end->used = 1;
        heap->ram_end->next = heap->size;
        heap->ram_end->prev = heap->size;

        heap->lfree = (struct mem *)heap->ram_start;

#if HEAP_SANITY_CHECK
        mem_heap_check_consistency(heap);
#endif

        return heap;
}

//==============================================================================
/**
 * @brief  Delete memory heap.
 *
 * @param  mem          memory heap
 *
 * @return NULL.
 */
//==============================================================================
static mem_heap_t *mem_heap_delete(mem_heap_t *mem)
{
        sys_free(mem);
        return NULL;
}

//==============================================================================
/**
 * @brief  Put a struct mem back on the heap
 *
 * @param  heap         heap object
 * @param  rmem         is the data portion of a struct mem as returned by a previous
 *                      call to _heap_alloc()
 */
//==============================================================================
static void mem_heap_free(mem_heap_t *heap, void *rmem)
{
        if (!heap || !rmem || !heap->size) {
                return;
        }

        if ((((uintptr_t)rmem) & (HEAP_ALIGN - 1)) != 0) {
                printf("HEAP: free: unaligned pointer\n");
                abort_now();
                return;
        }

        struct mem *mem = (struct mem *)(void *)((u8_t *)rmem - (SIZEOF_STRUCT_MEM + MEM_SANITY_OFFSET));
        if ((u8_t *)mem < heap->ram_start || (u8_t *)rmem + BLOCK_MIN_SIZE_ALIGNED > (u8_t *)heap->ram_end) {
                printf("HEAP: free: illegal pointer\n");
                abort_now();
                return;
        }

        if (mem->used > 1) {
                printf("HEAP: free: invalid usage indicator\n");
                abort_now();
                return;
        }

        if (!mem->used) {
                printf("HEAP: free: block unused\n");
                abort_now();
                return;
        }

        if (!link_valid(heap, mem)) {
                printf("HEAP: free: invalid link\n");
                abort_now();
                return;
        }

        /* block is validated, so stored user size can be trusted */
        overflow_check_element(mem);

        mem->used = 0;

        if (mem < heap->lfree) {
                /* the newly freed struct is now the lowest */
                heap->lfree = mem;
        }

        size_t blksize = (mem->next - (size_t)(((u8_t *)mem - heap->ram_start)));

#if HEAP_OVERFLOW_CHECK
        /*
         * Whole data area of free block must be filled by empty value,
         * because consistency check examine content of unused blocks.
         */
        u8_t *ptr = (u8_t *)mem + SIZEOF_STRUCT_MEM;
        memset(ptr, HEAP_EMPTY_REGION_VALUE, blksize - SIZEOF_STRUCT_MEM);
#endif

        heap->used -= blksize;

        plug_holes(heap, mem);

#if HEAP_SANITY_CHECK
        mem_heap_check_consistency(heap);
#endif
}

//==============================================================================
/**
 * @brief  Allocate a block of memory with a minimum of 'size' bytes.
 *         Note that the returned value will always be aligned (as defined by MEM_ALIGNMENT).
 *
 * @param  heap         heap object
 * @param  size_in      is the minimum size of the requested block in bytes.

 * @return Pointer to allocated memory or NULL if no free memory was found.
 */
//==============================================================================
static void *mem_heap_malloc(mem_heap_t *heap, size_t size_in)
{
        size_t ptr, ptr2, size;
        struct mem *mem, *mem2;
        size_t used;

        if (!heap || size_in == 0 || !heap->size) {
                return NULL;
        }

        /* Expand the size of the allocated memory region so that we can adjust for alignment. */
        size = MEM_ALIGN_SIZE(size_in);
        if (size < BLOCK_MIN_SIZE_ALIGNED) {
                /* every data block must be at least BLOCK_MIN_SIZE_ALIGNED long */
                size = BLOCK_MIN_SIZE_ALIGNED;
        }

        size += MEM_SANITY_REGION_BEFORE_ALIGNED + MEM_SANITY_REGION_AFTER_ALIGNED;

        if (size > heap->size || size < size_in) {
                return NULL;
        }

        /*
         * Scan through the heap searching for a free block that is big enough,
         * beginning with the lowest free block.
         */
        for (ptr = mem_to_ptr(heap, heap->lfree); ptr < heap->size - size;
                ptr = ptr_to_mem(heap, ptr)->next) {

                mem = ptr_to_mem(heap, ptr);

                if ((!mem->used) && (mem->next - (ptr + SIZEOF_STRUCT_MEM)) >= size) {
                        /*
                         * mem is not used and at least perfect fit is possible:
                         * mem->next - (ptr + SIZEOF_STRUCT_MEM) gives us the 'user data size' of mem
                         */

                        if (mem->next - (ptr + SIZEOF_STRUCT_MEM) >=
                                (size + SIZEOF_STRUCT_MEM + BLOCK_MIN_SIZE_ALIGNED)) {
                                /* (in addition to the above, we test if another struct mem
                                 * (SIZEOF_STRUCT_MEM) containing
                                 * at least BLOCK_MIN_SIZE_ALIGNED of data also fits in the 'user
                                 * data space' of 'mem')
                                 * -> split large block, create empty remainder,
                                 * remainder must be large enough to contain BLOCK_MIN_SIZE_ALIGNED data: if
                                 * mem->next - (ptr + (2*SIZEOF_STRUCT_MEM)) == size,
                                 * struct mem would fit in but no data between mem2 and mem2->next
                                 * @todo we could leave out BLOCK_MIN_SIZE_ALIGNED. We would create an empty
                                 *       region that couldn't hold data, but when mem->next gets freed,
                                 *       the 2 regions would be combined, resulting in more free memory
                                 */
                                ptr2 = ptr + SIZEOF_STRUCT_MEM + size;

                                /* create mem2 struct */
                                mem2 = ptr_to_mem(heap, ptr2);
                                mem2->used = 0;
                                mem2->next = mem->next;
                                mem2->prev = ptr;
                                /* and insert it between mem and mem->next */
                                mem->next = ptr2;
                                mem->used = 1;

                                if (mem2->next != heap->size) {
                                        ptr_to_mem(heap, mem2->next)->prev = ptr2;
                                }

                                used = (size + SIZEOF_STRUCT_MEM);
                        } else {
                                /* (a mem2 struct does no fit into the user data space of
                                 *  mem and mem->next will always
                                 * be used at this point: if not we have 2 unused structs
                                 * in a row, plug_holes should have
                                 * take care of this).
                                 * -> near fit or excact fit: do not split, no mem2 creation
                                 * also can't move mem->next directly behind mem, since mem->next
                                 * will always be used at this point!
                                 */
                                mem->used = 1;

                                used = (mem->next - mem_to_ptr(heap, mem));
                        }

                        if (mem == heap->lfree) {
                                volatile struct mem *cur = heap->lfree;

                                /* Find next free block after mem and update lowest free pointer */
                                while (cur->used && cur != heap->ram_end) {
                                        cur = ptr_to_mem(heap, cur->next);
                                }

                                heap->lfree = cur;
                        }

                        heap->used += used;

                        overflow_init_element(mem, size_in);

#if HEAP_SANITY_CHECK
                        mem_heap_check_consistency(heap);
#endif

                        return (u8_t *)mem + SIZEOF_STRUCT_MEM + MEM_SANITY_OFFSET;
                }
        }

        return NULL;
}

//==============================================================================
/**
 * @brief  Allocate a block of memory with a minimum of 'size' bytes aligned to
 *         selected boundary. Bigger block is allocated and its leading part is
 *         returned to the heap as free block, so the aligned pointer is a regular
 *         block (can be released by mem_heap_free()).
 *
 * @param  heap         heap object
 * @param  size_in      is the minimum size of the requested block in bytes.
 * @param  align        alignment (power of 2)
 *
 * @return Pointer to allocated memory or NULL if no free memory was found.
 */
//==============================================================================
static void *mem_heap_malloc_aligned(mem_heap_t *heap, size_t size_in, size_t align)
{
        if (align <= HEAP_ALIGN) {
                return mem_heap_malloc(heap, size_in);
        }

        /* leading part must be big enough to become a free block */
        const size_t lead_min = SIZEOF_STRUCT_MEM + BLOCK_MIN_SIZE_ALIGNED;

        if (size_in > (SIZE_MAX - align - lead_min)) {
                return NULL;
        }

        u8_t *p = mem_heap_malloc(heap, size_in + align + lead_min);
        if (!p || ((((uintptr_t)p) & (align - 1)) == 0)) {
                return p;
        }

        struct mem *mem = (struct mem *)(void *)(p - (SIZEOF_STRUCT_MEM + MEM_SANITY_OFFSET));
        uintptr_t q = (((uintptr_t)p) + lead_min + align - 1) & ~((uintptr_t)align - 1);
        struct mem *mem2 = (struct mem *)(void *)(q - (SIZEOF_STRUCT_MEM + MEM_SANITY_OFFSET));

        size_t ptr = mem_to_ptr(heap, mem);
        size_t ptr2 = mem_to_ptr(heap, mem2);

        /* aligned block takes the rest of allocated block */
        mem2->next = mem->next;
        mem2->prev = ptr;
        mem2->used = 1;

        if (mem2->next != heap->size) {
                ptr_to_mem(heap, mem2->next)->prev = ptr2;
        }

        /* leading part is free */
        mem->next = ptr2;
        mem->used = 0;
        heap->used -= (ptr2 - ptr);

#if HEAP_OVERFLOW_CHECK
        memset((u8_t *)mem + SIZEOF_STRUCT_MEM, HEAP_EMPTY_REGION_VALUE, ptr2 - ptr - SIZEOF_STRUCT_MEM);
#endif

        overflow_init_element(mem2, size_in);

        if (mem < heap->lfree) {
                heap->lfree = mem;
        }

        plug_holes(heap, mem);

#if HEAP_SANITY_CHECK
        mem_heap_check_consistency(heap);
#endif

        return (void *)q;
}

//==============================================================================
/**
 * @brief  Function check heap consistency.
 *
 * @param  heap         heap instance
 *
 * @return Return true if sanity correct, otherwise false.
 */
//==============================================================================
static bool mem_heap_check_consistency(mem_heap_t *heap)
{
        bool fail = false;

        HEAP_ASSERT(MEM_ALIGN_SIZE(heap->size) == heap->size, "HEAP: invalid heap size alignment\n", fail);
        if (fail) {
                abort_now();
                return false;
        }

        /* begin with first element here */
        struct mem *mem = (struct mem *)heap->ram_start;

        HEAP_ASSERT((mem->used == 0) || (mem->used == 1), "HEAP: element used invalid\n", fail);
        if (fail) {
                abort_now();
                return false;
        }

        u8_t last_used = mem->used;

        HEAP_ASSERT(mem->prev == 0, "HEAP: element prev ptr not valid\n", fail);
        if (fail) {
                abort_now();
                return false;
        }

        HEAP_ASSERT(mem->next <= heap->size, "HEAP: element next ptr invalid\n", fail);
        if (fail) {
                abort_now();
                return false;
        }

        HEAP_ASSERT(MEM_ALIGN_SIZE(mem->next) == mem->next, "HEAP: element next ptr unaligned\n", fail);
        if (fail) {
                abort_now();
                return false;
        }

        /* check all elements before the end of the heap */
        size_t max = heap->size / SIZEOF_STRUCT_MEM;

        for (mem = ptr_to_mem(heap, mem->next); ((u8_t *)mem > heap->ram_start) && (mem < heap->ram_end);
                mem = ptr_to_mem(heap, mem->next)) {

#if HEAP_OVERFLOW_CHECK
                if (mem->used) {
                        overflow_check_element(mem);
                } else {
                        u8_t *ptr = (u8_t *)mem + SIZEOF_STRUCT_MEM;
                        size_t blksize = (mem->next - (size_t)(((u8_t *)mem - heap->ram_start))) -
                                SIZEOF_STRUCT_MEM;

                        for (size_t i = 0; i < blksize; i++) {
                                HEAP_ASSERT(ptr[i] == HEAP_EMPTY_REGION_VALUE,
                                        "HEAP: empty element overwritten\n", fail);
                                if (fail) {
                                        abort_now();
                                        return false;
                                }
                        }
                }
#endif

                HEAP_ASSERT(MEM_ALIGN_SIZE((uintptr_t)mem) == (uintptr_t)mem, "HEAP: element unaligned\n",
                        fail);
                if (fail) {
                        abort_now();
                        return false;
                }

                HEAP_ASSERT(mem->prev <= heap->size, "HEAP: element prev ptr invalid\n", fail);
                if (fail) {
                        abort_now();
                        return false;
                }

                HEAP_ASSERT(mem->next <= heap->size, "HEAP: element next ptr invalid\n", fail);
                if (fail) {
                        abort_now();
                        return false;
                }

                HEAP_ASSERT(MEM_ALIGN_SIZE(mem->prev) == mem->prev, "HEAP: element prev ptr unaligned\n", fail);
                if (fail) {
                        abort_now();
                        return false;
                }

                HEAP_ASSERT(MEM_ALIGN_SIZE(mem->next) == mem->next, "HEAP: element next ptr unaligned\n", fail);
                if (fail) {
                        abort_now();
                        return false;
                }

                if (last_used == 0) {
                        /* 2 unused elements in a row? */
                        HEAP_ASSERT(mem->used == 1, "HEAP: 2 element unused in row?\n", fail);
                        if (fail) {
                                abort_now();
                                return false;
                        }
                } else {
                        HEAP_ASSERT((mem->used == 0) || (mem->used == 1), "HEAP: element used invalid\n",
                                fail);
                        if (fail) {
                                abort_now();
                                return false;
                        }
                }

                HEAP_ASSERT(link_valid(heap, mem), "HEAP: element link invalid\n", fail);
                if (fail) {
                        abort_now();
                        return false;
                }

                /* used/unused altering */
                last_used = mem->used;

                HEAP_ASSERT(--max > 0, "HEAP: sanity: dead loop\n", fail);
                if (fail) {
                        abort_now();
                        return false;
                }
        }

        HEAP_ASSERT(mem == ptr_to_mem(heap, heap->size), "HEAP: end ptr sanity\n", fail);
        if (fail) {
                abort_now();
                return false;
        }

        HEAP_ASSERT(mem->used == 1, "HEAP: element used invalid\n", fail);
        if (fail) {
                abort_now();
                return false;
        }

        HEAP_ASSERT(mem->prev == heap->size, "HEAP: element prev ptr invalid\n", fail);
        if (fail) {
                abort_now();
                return false;
        }

        HEAP_ASSERT(mem->next == heap->size, "HEAP: element next ptr invalid\n", fail);
        if (fail) {
                abort_now();
                return false;
        }

        return true;
}

//==============================================================================
/**
 * @brief  Function return free heap
 *
 * @param  heap         heap object
 *
 * @return Free heap value
 */
//==============================================================================
static size_t mem_heap_get_free(mem_heap_t *heap)
{
        return (heap->size - heap->used);
}

//==============================================================================
/**
 * @brief  Function return used heap
 *
 * @param  heap         heap object
 *
 * @return Use heap value
 */
//==============================================================================
static size_t mem_heap_get_used(mem_heap_t *heap)
{
        return heap->used;
}

//==============================================================================
/**
 * @brief  Function return heap size
 *
 * @param  heap         heap object
 *
 * @return Heap size
 */
//==============================================================================
static size_t mem_heap_get_size(mem_heap_t *heap)
{
        if (heap->size) {
                return heap->size + SIZEOF_STRUCT_MEM;
        } else {
                return 0;
        }
}

//==============================================================================
/**
 * @brief  Function return usable size of selected block
 *
 * @param  heap     heap object
 * @param  rmem     memory block
 *
 * @return Usable block size (user data), 0 on error
 */
//==============================================================================
static size_t mem_heap_get_block_size(mem_heap_t *heap, void *rmem)
{
        if (!heap || !rmem || !heap->size) {
                return 0;
        }

        if ((((uintptr_t)rmem) & (HEAP_ALIGN - 1)) != 0) {
                printf("HEAP: blksize: unaligned pointer\n");
                return 0;
        }

        struct mem *mem = (struct mem *)(void *)((u8_t *)rmem - (SIZEOF_STRUCT_MEM + MEM_SANITY_OFFSET));
        if ((u8_t *)mem < heap->ram_start || (u8_t *)rmem + BLOCK_MIN_SIZE_ALIGNED > (u8_t *)heap->ram_end) {
                printf("HEAP: blksize: illegal pointer\n");
                return 0;
        }

        if (mem->used > 1) {
                printf("HEAP: blksize: invalid usage indicator\n");
                return 0;
        }

        if (!mem->used) {
                printf("HEAP: blksize: block unused\n");
                return 0;
        }

        if (!link_valid(heap, mem)) {
                printf("HEAP: blksize: invalid link\n");
                return 0;
        }

#if HEAP_OVERFLOW_CHECK
        return mem->user_size;
#else
        return (mem->next - (size_t)(((u8_t *)mem - heap->ram_start))) - SIZEOF_STRUCT_MEM;
#endif
}

//==============================================================================
/**
 * @brief  Change size of block without moving it.
 *
 * @param  heap         memory heap of block
 * @param  rmem         block
 * @param  size_in      new size
 *
 * @return True if size was changed.
 */
//==============================================================================
static bool mem_heap_resize(mem_heap_t *heap, void *rmem, size_t size_in)
{
        if (mem_heap_get_block_size(heap, rmem) == 0) {
                return false;
        }

        size_t size = max(MEM_ALIGN_SIZE(size_in), BLOCK_MIN_SIZE_ALIGNED) +
                MEM_SANITY_REGION_BEFORE_ALIGNED + MEM_SANITY_REGION_AFTER_ALIGNED;

        if (size > heap->size) {
                return false;
        }

        struct mem *mem = (struct mem *)(void *)((u8_t *)rmem - (SIZEOF_STRUCT_MEM + MEM_SANITY_OFFSET));
        size_t ptr = mem_to_ptr(heap, mem);
        size_t block = mem->next - ptr;
        size_t current = block - SIZEOF_STRUCT_MEM;

        /* memory heap of large block: only small change, otherwise memory is wasted */
        if (heap->large and ((size > current) or (size < current - (current / 8)))) {
                return false;
        }

        overflow_check_element(mem);

        struct mem *nmem = ptr_to_mem(heap, mem->next);
        bool join = (nmem != heap->ram_end) and not nmem->used;
        size_t end = join ? nmem->next : mem->next;

        if (size > (end - ptr - SIZEOF_STRUCT_MEM)) {
                return false;
        }

        bool lfree_joined = join and (heap->lfree == nmem);

        if ((end - ptr - SIZEOF_STRUCT_MEM - size) >= (SIZEOF_STRUCT_MEM + BLOCK_MIN_SIZE_ALIGNED)) {
                size_t ptr2 = ptr + SIZEOF_STRUCT_MEM + size;
                struct mem *mem2 = ptr_to_mem(heap, ptr2);

#if HEAP_OVERFLOW_CHECK
                memset(mem2, HEAP_EMPTY_REGION_VALUE, end - ptr2);
#endif
                mem2->used = 0;
                mem2->next = end;
                mem2->prev = ptr;
                mem->next = ptr2;

                if (end != heap->size) {
                        ptr_to_mem(heap, end)->prev = ptr2;
                }

                if (lfree_joined or (mem2 < heap->lfree)) {
                        heap->lfree = mem2;
                }

        } else {
                mem->next = end;

                if (end != heap->size) {
                        ptr_to_mem(heap, end)->prev = ptr;
                }

                if (lfree_joined) {
                        volatile struct mem *cur = ptr_to_mem(heap, end);

                        while (cur->used and (cur != heap->ram_end)) {
                                cur = ptr_to_mem(heap, cur->next);
                        }

                        heap->lfree = cur;
                }
        }

        heap->used = heap->used - block + (mem->next - ptr);

        overflow_init_element(mem, size_in);

#if HEAP_SANITY_CHECK
        mem_heap_check_consistency(heap);
#endif

        return true;
}

//==============================================================================
/**
 * @brief  Remove memory heap from list and return it to the system.
 *
 * @param  heap         heap instance
 * @param  mem          memory heap to remove
 * @param  prev         previous element of list (NULL: first element)
 */
//==============================================================================
static void remove_mem_heap(_libc_heap_t *heap, mem_heap_t *mem, mem_heap_t *prev)
{
        if (prev) {
                prev->next = mem->next;
        } else {
                heap->mem = mem->next;
        }

        if (heap->spare == mem) {
                heap->spare = NULL;
        }

        mem_heap_delete(mem);
}

//==============================================================================
/**
 * @brief  Return spare memory heap to the system, if it is empty.
 *
 * @param  heap         heap instance
 *
 * @return True if memory heap was released.
 */
//==============================================================================
static bool release_spare(_libc_heap_t *heap)
{
        mem_heap_t *prev = NULL;

        for (mem_heap_t *mem = heap->mem; mem; mem = mem->next) {
                if ((mem == heap->spare) and (mem_heap_get_used(mem) == 0)) {
                        remove_mem_heap(heap, mem, prev);
                        return true;
                }

                prev = mem;
        }

        return false;
}

//==============================================================================
/**
 * @brief  Handle memory heap that became empty. One empty memory heap of
 *         limited size is kept as spare (the bigger one), others are returned
 *         to the system.
 *
 * @param  heap         heap instance
 * @param  mem          empty memory heap
 * @param  prev         previous element of list (NULL: first element)
 */
//==============================================================================
static void release_empty(_libc_heap_t *heap, mem_heap_t *mem, mem_heap_t *prev)
{
        mem_heap_t *spare = heap->spare;

        /* size of memory block of system, without descriptor */
        if (mem->size > (__LIBC_HEAP_SPARE_SIZE__ + (4 * SIZEOF_STRUCT_MEM))) {
                remove_mem_heap(heap, mem, prev);

        } else if (not spare or (spare == mem) or (mem_heap_get_used(spare) != 0)) {
                heap->spare = mem;

        } else if (mem->size <= spare->size) {
                remove_mem_heap(heap, mem, prev);

        } else {
                release_spare(heap);
                heap->spare = mem;
        }
}

//==============================================================================
/**
 * @brief  Create new heap instance.
 *
 * @param  size          minimal memory allocation size
 *
 * @return One of errno value.
 */
//==============================================================================
_libc_heap_t *_libc_heap_new(size_t alloc_block_size)
{
        if (alloc_block_size == 0) {
                return NULL;
        }

        if (not _libc_atomic_check()) {
                errno = ENOTSUP;
                return NULL;
        }

        _libc_heap_t *heap = sys_malloc(sizeof(*heap));
        if (not heap) {
                return NULL;
        }

        atomic_flag_clear(&heap->futex);
        heap->alloc_block_size = alloc_block_size;
        heap->mem = NULL;
        heap->spare = NULL;

        return heap;
}

//==============================================================================
/**
 * @brief  Delete heap instance.
 *
 * @param  heap         heap instance.
 *
 * @return NULL.
 */
//==============================================================================
_libc_heap_t *_libc_heap_delete(_libc_heap_t *heap)
{
        if (not heap) {
                return NULL;
        }

        mem_heap_t *mem = heap->mem;

        while (mem) {
                mem_heap_t *next = mem->next;
                mem_heap_delete(mem);
                mem = next;
        }

        sys_free(heap);

        return NULL;
}

//==============================================================================
/**
 * @brief  Free memory block from heap.
 *
 * @param  heap         heap instance
 * @param  ptr          pointer
 *
 * @return NULL.
 */
//==============================================================================
void *_libc_heap_free(_libc_heap_t *heap, void *ptr)
{
        if (not heap or not ptr) {
                return NULL;
        }

        protect(heap);

        mem_heap_t *mem = heap->mem;
        mem_heap_t *mem_prev = NULL;

        while (mem) {
                if ((ptr >= cast(void *, mem->ram_start)) and (ptr < cast(void *, mem->ram_end))) {

                        mem_heap_free(mem, ptr);

                        if (mem_heap_get_used(mem) == 0) {
                                if (mem->large) {
                                        remove_mem_heap(heap, mem, mem_prev);
                                } else {
                                        release_empty(heap, mem, mem_prev);
                                }
                        }

                        break;
                }

                mem_prev = mem;
                mem = mem->next;
        }

        unprotect(heap);

        if (not mem) {
                /* pointer does not belong to this heap */
                errno = EFAULT;
        }

        return NULL;
}

//==============================================================================
/**
 * @brief  Allocate memory block aligned to selected boundary. Block can be
 *         released by _libc_heap_free().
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

        /* guard against block size calculation overflow */
        if (size > (SIZE_MAX / 4)) {
                return NULL;
        }

        void *ptr = NULL;

        /*
         * Large block has own memory heap: it does not leave holes in heaps
         * that are kept by small blocks, and its memory returns to the system
         * after release. Programs that selected bigger allocation block size
         * use common heaps.
         */
#if __LIBC_HEAP_LARGE_BLOCK_SIZE__ > 0
        bool large = (size >= __LIBC_HEAP_LARGE_BLOCK_SIZE__) and (size >= heap->alloc_block_size);
#else
        bool large = false;
#endif

        protect(heap);

        mem_heap_t *mem = heap->mem;
        mem_heap_t *mem_last = heap->mem;

        while (mem) {
                if (not large and not mem->large and (mem_heap_get_free(mem) >= size)) {
                        ptr = mem_heap_malloc_aligned(mem, size, align);
                        if (ptr) {
                                break;
                        }
                }

                mem_last = mem;
                mem = mem->next;
        }

        if (not ptr) {
                /*
                 * New memory heap must contain requested block with
                 * all overheads (aligned size, sanity regions, block header).
                 */
                size_t required = MEM_ALIGN_SIZE(max(size, BLOCK_MIN_SIZE_ALIGNED)) +
                                  MEM_SANITY_REGION_BEFORE_ALIGNED + MEM_SANITY_REGION_AFTER_ALIGNED +
                                  SIZEOF_STRUCT_MEM;

                /* aligned block: alignment and leading free block */
                if (align > HEAP_ALIGN) {
                        required += align + SIZEOF_STRUCT_MEM + BLOCK_MIN_SIZE_ALIGNED;
                }

                size_t heap_size = large ? required
                                         : ((required / heap->alloc_block_size) + 1) * heap->alloc_block_size;

                mem = mem_heap_new(heap_size);
                if (not mem and release_spare(heap)) {

                        /* the last heap could be removed */
                        mem_last = heap->mem;
                        while (mem_last and mem_last->next) {
                                mem_last = mem_last->next;
                        }

                        mem = mem_heap_new(heap_size);
                }

                if (mem) {
                        mem->large = large;
                        ptr = mem_heap_malloc_aligned(mem, size, align);

                        if (ptr) {
                                if (mem_last) {
                                        mem_last->next = mem;
                                } else {
                                        heap->mem = mem;
                                }
                        } else {
                                mem_heap_delete(mem);
                        }
                }
        }

        /* system has no memory: use free space of any memory heap */
        for (mem = heap->mem; mem and not ptr; mem = mem->next) {
                if (mem_heap_get_free(mem) >= size) {
                        ptr = mem_heap_malloc_aligned(mem, size, align);
                }
        }

        unprotect(heap);

        return ptr;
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
 * @brief  Get free heap space (all memory heaps).
 *
 * @param  heap         heap instance
 *
 * @return Free bytes.
 */
//==============================================================================
size_t _libc_heap_get_free(_libc_heap_t *heap)
{
        if (not heap) {
                return 0;
        }

        size_t free = 0;
        protect(heap);

        mem_heap_t *mem = heap->mem;

        while (mem) {
                free += mem_heap_get_free(mem);
                mem = mem->next;
        }

        unprotect(heap);

        return free;
}

//==============================================================================
/**
 * @brief  Get used heap space (all memory heaps).
 *
 * @param  heap         heap instance
 *
 * @return Used bytes.
 */
//==============================================================================
size_t _libc_heap_get_used(_libc_heap_t *heap)
{
        if (not heap) {
                return 0;
        }

        size_t used = 0;
        protect(heap);

        mem_heap_t *mem = heap->mem;

        while (mem) {
                used += mem_heap_get_used(mem);
                mem = mem->next;
        }

        unprotect(heap);

        return used;
}

//==============================================================================
/**
 * @brief  Get heap size (all memory heaps).
 *
 * @param  heap         heap instance
 *
 * @return Sum in bytes.
 */
//==============================================================================
size_t _libc_heap_get_size(_libc_heap_t *heap)
{
        if (not heap) {
                return 0;
        }

        size_t size = 0;
        protect(heap);

        mem_heap_t *mem = heap->mem;

        while (mem) {
                size += mem_heap_get_size(mem);
                mem = mem->next;
        }

        unprotect(heap);

        return size;
}

//==============================================================================
/**
 * @brief  Change size of memory block without moving it (shrink or grow into
 *         the next free block).
 *
 * @param  heap         heap instance
 * @param  ptr          memory block
 * @param  size         new block size
 *
 * @return True if size was changed, otherwise block is not modified and new
 *         block must be allocated.
 */
//==============================================================================
bool _libc_heap_resize(_libc_heap_t *heap, void *ptr, size_t size)
{
        if (not heap or not ptr or not size or (size > (SIZE_MAX / 4))) {
                return false;
        }

        bool resized = false;
        protect(heap);

        mem_heap_t *mem = heap->mem;
        while (mem and not((ptr >= cast(void *, mem->ram_start)) and (ptr < cast(void *, mem->ram_end)))) {
                mem = mem->next;
        }

        if (mem) {
#if __LIBC_HEAP_LARGE_BLOCK_SIZE__ > 0
                /* growing large block is moved to own memory heap */
                bool large = (size >= __LIBC_HEAP_LARGE_BLOCK_SIZE__) and (size >= heap->alloc_block_size);

                if (mem->large or not large or (size <= mem_heap_get_block_size(mem, ptr))) {
                        resized = mem_heap_resize(mem, ptr, size);
                }
#else
                resized = mem_heap_resize(mem, ptr, size);
#endif
        }

        unprotect(heap);

        return resized;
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
        if (not heap or not ptr) {
                return 0;
        }

        size_t size = 0;
        protect(heap);

        mem_heap_t *mem = heap->mem;

        while (mem) {
                if ((ptr >= cast(void *, mem->ram_start)) and (ptr < cast(void *, mem->ram_end))) {
                        size = mem_heap_get_block_size(mem, ptr);
                        break;
                }

                mem = mem->next;
        }

        unprotect(heap);

        return size;
}

//==============================================================================
/**
 * @brief  Check heap consistency (all memory heaps).
 *
 * @param  heap         heap instance
 *
 * @return True if consistent, otherwise false.
 */
//==============================================================================
bool _libc_heap_is_consistent(_libc_heap_t *heap)
{
        if (not heap) {
                return false;
        }

        bool consistent = true;
        protect(heap);

        mem_heap_t *mem = heap->mem;

        while (mem) {
                consistent = mem_heap_check_consistency(mem);
                if (not consistent) {
                        break;
                }
                mem = mem->next;
        }

        unprotect(heap);

        return consistent;
}

//==============================================================================
/**
 * @brief  Set heap allocation size. It is minimal memory block size that will
 *         be requested from system to be used as heap memory.
 *
 * @param  alloc_block_size     allocation block size
 *
 * @return One of errno value.
 */
//==============================================================================
int _libc_heap_set_allocation_size(_libc_heap_t *heap, size_t alloc_block_size)
{
        if (not heap) {
                return EINVAL;
        }

        protect(heap);
        heap->alloc_block_size = max(alloc_block_size, 64);
        unprotect(heap);

        return 0;
}

//==============================================================================
/**
 * @brief  Return unused memory of heap to the system (spare memory block).
 *
 * @param  heap         heap instance
 */
//==============================================================================
void _libc_heap_trim(_libc_heap_t *heap)
{
        if (heap) {
                protect(heap);
                release_spare(heap);
                unprotect(heap);
        }
}

#endif /* __LIBC_HEAP_ALGORITHM__ == 1 */

/*==============================================================================
  End of file
==============================================================================*/
