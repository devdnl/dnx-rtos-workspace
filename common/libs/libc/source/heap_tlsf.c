/*==============================================================================
File    heap_tlsf.c

Author  Daniel Zorychta

Brief   Heap of program with TLSF (Two-Level Segregated Fit) algorithm
        (__LIBC_HEAP_ALGORITHM__ is 2).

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

#pragma GCC optimize("Ofast")

/*
 * Heap with the same behaviour as heap.c (memory heaps allocated from system,
 * spare memory heap, own memory heaps for large blocks), but free block of
 * requested size is found in constant time.
 *
 * Free blocks of all memory heaps are kept on lists segregated by size: exact
 * sizes below SMALL_SIZE, then SUB_COUNT ranges for each power of 2 up to
 * 2^(MSB_MAX + 1), bigger blocks are on one list. Bitmap points to the first
 * non-empty list that surely has a big enough block. Release of block looks
 * for its memory heap (as heap.c: time grows with number of memory heaps, not
 * with number of blocks).
 */

/*==============================================================================
  Include files
==============================================================================*/
#include "heap.h"
#include "atomic.h"
#include <stdio.h>
#include <string.h>
#include <dnx/misc.h>
#include <stdatomic.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>

#if __LIBC_HEAP_ALGORITHM__ == 2

#ifndef __LIBC_HEAP_LARGE_BLOCK_SIZE__
#define __LIBC_HEAP_LARGE_BLOCK_SIZE__ 0
#endif

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define HEAP_ALIGN sizeof(int)

#define ALIGN_SIZE(size) (((size) + HEAP_ALIGN - 1) & ~(size_t)(HEAP_ALIGN - 1))

#define SMALL_BITS  6
#define SMALL_SIZE  (1u << SMALL_BITS)
#define SMALL_COUNT (SMALL_SIZE / HEAP_ALIGN)
#define SUB_BITS    3
#define SUB_COUNT   (1u << SUB_BITS)
#define MSB_MAX     12

/* index of list of blocks of size 2^(MSB_MAX + 1) and bigger */
#define LIST_HUGE  (SMALL_COUNT + (MSB_MAX - SMALL_BITS + 1) * SUB_COUNT)
#define LIST_COUNT (LIST_HUGE + 1)
#define MAP_COUNT  ((LIST_COUNT + 31) / 32)

/* flag of used block stored in size of block */
#define USED 1u

#if __LIBC_HEAP_OVERFLOW_CHECK__
#define GUARD_SIZE __LIBC_HEAP_OVF_REGION_SIZE__
#else
#define GUARD_SIZE 0
#endif

#define HDR_SIZE  ALIGN_SIZE(sizeof(struct mem))
#define BLOCK_MIN ALIGN_SIZE(sizeof(struct links))
#define SPLIT_MIN (HDR_SIZE + BLOCK_MIN)

#define HEAP_ASSERT(_cond, _msg) \
        if (!(_cond)) {          \
                printf(_msg);    \
                abort_now();     \
                return false;    \
        }

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
/** header of block */
struct mem {
        struct mem *prev; //!< previous block of memory heap, NULL if first
        size_t size;      //!< size of data area, bit 0: block is used
#if __LIBC_HEAP_OVERFLOW_CHECK__
        size_t user_size; //!< size requested by program
#endif
};

/** links of free list, placed in data area of free block */
struct links {
        struct mem *next;
        struct mem *prev;
};

/** memory heap: block of memory allocated from system */
typedef struct arena {
        struct arena *next;
        struct mem *first; //!< the first block
        struct mem *end;   //!< end marker: used block of size 0
        bool large;        //!< memory heap of single large block
} arena_t;

struct _libc_heap {
        atomic_flag futex;
        arena_t *arena;
        arena_t *spare; //!< empty memory heap not returned to the system
        size_t alloc_block_size;
        u32_t map[MAP_COUNT];
        struct mem *list[LIST_COUNT];
};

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
 * @brief  Protect access to heap.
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
 * @brief  Function return size of data area of block.
 *
 * @param  mem          block
 *
 * @return Size.
 */
//==============================================================================
static size_t data_size(const struct mem *mem)
{
        return mem->size & ~(size_t)USED;
}

//==============================================================================
/**
 * @brief  Function return data area of block.
 *
 * @param  mem          block
 *
 * @return Data area.
 */
//==============================================================================
static u8_t *data_of(const struct mem *mem)
{
        return (u8_t *)mem + HDR_SIZE;
}

//==============================================================================
/**
 * @brief  Function return the next block.
 *
 * @param  mem          block
 *
 * @return Block.
 */
//==============================================================================
static struct mem *next_of(const struct mem *mem)
{
        return (struct mem *)(void *)(data_of(mem) + data_size(mem));
}

//==============================================================================
/**
 * @brief  Function return free list links of free block.
 *
 * @param  mem          block
 *
 * @return Links.
 */
//==============================================================================
static struct links *links_of(const struct mem *mem)
{
        return (struct links *)(void *)data_of(mem);
}

//==============================================================================
/**
 * @brief  Function return index of list of blocks of selected size.
 *
 * @param  size         size of data area
 *
 * @return List index.
 */
//==============================================================================
static u32_t list_index(size_t size)
{
        if (size < SMALL_SIZE) {
                return size / HEAP_ALIGN;
        }

        u32_t msb = 31 - __builtin_clz((u32_t)size);
        if (msb > MSB_MAX) {
                return LIST_HUGE;
        }

        return SMALL_COUNT + (msb - SMALL_BITS) * SUB_COUNT + ((size >> (msb - SUB_BITS)) & (SUB_COUNT - 1));
}

//==============================================================================
/**
 * @brief  Function return the first non-empty list.
 *
 * @param  heap         heap instance
 * @param  idx          first list to examine
 *
 * @return List index or LIST_COUNT.
 */
//==============================================================================
static u32_t next_list(const _libc_heap_t *heap, u32_t idx)
{
        for (u32_t i = idx / 32; i < MAP_COUNT; i++) {
                u32_t map = heap->map[i];
                if (i == idx / 32) {
                        map &= ~0u << (idx % 32);
                }

                if (map) {
                        return i * 32 + __builtin_ctz(map);
                }
        }

        return LIST_COUNT;
}

//==============================================================================
/**
 * @brief  Function add free block to the list of its size.
 *
 * @param  heap         heap instance
 * @param  mem          block
 */
//==============================================================================
static void insert_block(_libc_heap_t *heap, struct mem *mem)
{
        u32_t idx = list_index(data_size(mem));
        struct mem *head = heap->list[idx];

        links_of(mem)->next = head;
        links_of(mem)->prev = NULL;

        if (head) {
                links_of(head)->prev = mem;
        }

        heap->list[idx] = mem;
        heap->map[idx / 32] |= 1u << (idx % 32);
}

//==============================================================================
/**
 * @brief  Function remove free block from its list (block size not changed yet).
 *
 * @param  heap         heap instance
 * @param  mem          block
 */
//==============================================================================
static void remove_block(_libc_heap_t *heap, struct mem *mem)
{
        struct mem *next = links_of(mem)->next;
        struct mem *prev = links_of(mem)->prev;

        if (next) {
                links_of(next)->prev = prev;
        }

        if (prev) {
                links_of(prev)->next = next;

        } else {
                u32_t idx = list_index(data_size(mem));
                heap->list[idx] = next;

                if (!next) {
                        heap->map[idx / 32] &= ~(1u << (idx % 32));
                }
        }
}

//==============================================================================
/**
 * @brief  Function fill unused space of free block (overflow check).
 *
 * @param  mem          free block
 */
//==============================================================================
static void fill_free(struct mem *mem)
{
#if __LIBC_HEAP_OVERFLOW_CHECK__
        memset(data_of(mem) + BLOCK_MIN, __LIBC_HEAP_EMPTY_REGION_VALUE__, data_size(mem) - BLOCK_MIN);
#else
        (void)mem;
#endif
}

//==============================================================================
/**
 * @brief  Function initialize guard regions of used block.
 *
 * @param  mem          block
 * @param  user_size    size requested by program
 */
//==============================================================================
static void guard_init(struct mem *mem, size_t user_size)
{
#if __LIBC_HEAP_OVERFLOW_CHECK__
        mem->user_size = user_size;
        memset(data_of(mem), 0xFA, GUARD_SIZE);
        memset(data_of(mem) + GUARD_SIZE + user_size, 0xFB, GUARD_SIZE);
#else
        (void)mem;
        (void)user_size;
#endif
}

//==============================================================================
/**
 * @brief  Function check guard regions of used block.
 *
 * @param  mem          block
 *
 * @return True if regions are not modified.
 */
//==============================================================================
static bool guard_check(const struct mem *mem)
{
#if __LIBC_HEAP_OVERFLOW_CHECK__
        const u8_t *before = data_of(mem);
        const u8_t *after = data_of(mem) + GUARD_SIZE + mem->user_size;

        for (size_t i = 0; i < GUARD_SIZE; i++) {
                HEAP_ASSERT(before[i] == 0xFA, "HEAP: block underflow\n");
                HEAP_ASSERT(after[i] == 0xFB, "HEAP: block overflow\n");
        }
#else
        (void)mem;
#endif
        return true;
}

//==============================================================================
/**
 * @brief  Function check if memory heap has no used blocks.
 *
 * @param  arena        memory heap
 *
 * @return True if empty.
 */
//==============================================================================
static bool arena_is_empty(const arena_t *arena)
{
        return not(arena->first->size & USED) and (next_of(arena->first) == arena->end);
}

//==============================================================================
/**
 * @brief  Function return used bytes (with block headers) of memory heap.
 *
 * @param  arena        memory heap
 *
 * @return Used bytes.
 */
//==============================================================================
static size_t arena_used(const arena_t *arena)
{
        size_t used = 0;

        for (const struct mem *mem = arena->first; mem != arena->end; mem = next_of(mem)) {
                if (mem->size & USED) {
                        used += HDR_SIZE + data_size(mem);
                }
        }

        return used;
}

//==============================================================================
/**
 * @brief  Function create memory heap.
 *
 * @param  size         size of data area of the first block
 * @param  extra        additional space before the block (alignment)
 *
 * @return Memory heap or NULL.
 */
//==============================================================================
static arena_t *arena_new(size_t size, size_t extra)
{
        arena_t *arena = sys_zalloc(sizeof(*arena) + extra + HDR_SIZE + size + HDR_SIZE);
        if (arena) {
                arena->first = (struct mem *)(void *)(arena + 1);
        }

        return arena;
}

//==============================================================================
/**
 * @brief  Function set up the first block and end marker of memory heap.
 *
 * @param  arena        memory heap
 * @param  size         size of data area of the first block
 */
//==============================================================================
static void arena_init(arena_t *arena, size_t size)
{
        arena->first->prev = NULL;
        arena->first->size = size;
        arena->end = next_of(arena->first);
        arena->end->prev = arena->first;
        arena->end->size = USED;
}

//==============================================================================
/**
 * @brief  Function release memory heap that has no used blocks.
 *
 * @param  heap         heap instance
 * @param  arena        memory heap
 */
//==============================================================================
static void arena_delete(_libc_heap_t *heap, arena_t *arena)
{
        for (arena_t **link = &heap->arena; *link; link = &(*link)->next) {
                if (*link == arena) {
                        *link = arena->next;
                        break;
                }
        }

        if (heap->spare == arena) {
                heap->spare = NULL;
        }

        /* free block of common memory heap is on list */
        if (not arena->large) {
                remove_block(heap, arena->first);
        }

        sys_free(arena);
}

//==============================================================================
/**
 * @brief  Function release spare memory heap.
 *
 * @param  heap         heap instance
 *
 * @return True if memory was released.
 */
//==============================================================================
static bool release_spare(_libc_heap_t *heap)
{
        if (heap->spare and arena_is_empty(heap->spare)) {
                arena_delete(heap, heap->spare);
                return true;
        }

        return false;
}

//==============================================================================
/**
 * @brief  Function decide if empty memory heap is released or kept as spare.
 *
 * @param  heap         heap instance
 * @param  arena        empty memory heap
 */
//==============================================================================
static void release_empty(_libc_heap_t *heap, arena_t *arena)
{
        arena_t *spare = heap->spare;
        size_t size = data_size(arena->first);

        if (size > (__LIBC_HEAP_SPARE_SIZE__ + (4 * HDR_SIZE))) {
                arena_delete(heap, arena);

        } else if (not spare or (spare == arena) or not arena_is_empty(spare)) {
                heap->spare = arena;

        } else if (size <= data_size(spare->first)) {
                arena_delete(heap, arena);

        } else {
                release_spare(heap);
                heap->spare = arena;
        }
}

//==============================================================================
/**
 * @brief  Function return space before aligned block placed in free block.
 *
 * @param  mem          free block
 * @param  align        alignment of data (power of 2)
 *
 * @return Gap size, 0 or space for a free block.
 */
//==============================================================================
static size_t gap_of(const struct mem *mem, size_t align)
{
        if (align <= HEAP_ALIGN) {
                return 0;
        }

        uintptr_t data = (uintptr_t)data_of(mem) + GUARD_SIZE;
        size_t gap = ((data + align - 1) & ~(uintptr_t)(align - 1)) - data;

        while (gap and (gap < SPLIT_MIN)) {
                gap += align;
        }

        return gap;
}

//==============================================================================
/**
 * @brief  Function check if block of selected size and alignment fits in free
 *         block.
 *
 * @param  mem          free block
 * @param  size         size of data area
 * @param  align        alignment of data
 *
 * @return True if fits.
 */
//==============================================================================
static bool fits(const struct mem *mem, size_t size, size_t align)
{
        size_t gap = gap_of(mem, align);
        return (data_size(mem) >= gap) and (data_size(mem) - gap >= size);
}

//==============================================================================
/**
 * @brief  Function find free block for allocation.
 *
 * @param  heap         heap instance
 * @param  size         size of data area
 * @param  align        alignment of data
 *
 * @return Free block or NULL.
 */
//==============================================================================
static struct mem *find_block(const _libc_heap_t *heap, size_t size, size_t align)
{
        /* constant time: list whose all blocks are big enough */
        size_t need = size + ((align > HEAP_ALIGN) ? (align + SPLIT_MIN) : 0);
        if (need >= SMALL_SIZE) {
                need += (1u << (31 - __builtin_clz((u32_t)need) - SUB_BITS)) - 1;
        }

        u32_t idx = next_list(heap, list_index(need));
        if ((idx < LIST_HUGE) and fits(heap->list[idx], size, align)) {
                return heap->list[idx];
        }

        /* there is no such list: check lists that can have block that fits */
        for (idx = next_list(heap, list_index(size)); idx < LIST_COUNT; idx = next_list(heap, idx + 1)) {
                for (struct mem *mem = heap->list[idx]; mem; mem = links_of(mem)->next) {
                        if (fits(mem, size, align)) {
                                return mem;
                        }
                }
        }

        return NULL;
}

//==============================================================================
/**
 * @brief  Function split block that is not on list.
 *
 * @param  mem          block
 * @param  size         size of data area of the first part
 *
 * @return The second part (not used, not on list).
 */
//==============================================================================
static struct mem *split_block(struct mem *mem, size_t size)
{
        size_t rest = data_size(mem) - size - HDR_SIZE;

        mem->size = size;

        struct mem *mem2 = next_of(mem);
        mem2->prev = mem;
        mem2->size = rest;
        next_of(mem2)->prev = mem2;

        return mem2;
}

//==============================================================================
/**
 * @brief  Function allocate block in free block of any memory heap.
 *
 * @param  heap         heap instance
 * @param  size         size of data area
 * @param  align        alignment of data
 *
 * @return Used block or NULL.
 */
//==============================================================================
static struct mem *take_block(_libc_heap_t *heap, size_t size, size_t align)
{
        struct mem *mem = find_block(heap, size, align);
        if (not mem) {
                return NULL;
        }

        remove_block(heap, mem);

        size_t gap = gap_of(mem, align);
        if (gap) {
                /* leading part remains free */
                struct mem *mem2 = split_block(mem, gap - HDR_SIZE);
                insert_block(heap, mem);
                mem = mem2;
        }

        if (data_size(mem) - size >= SPLIT_MIN) {
                insert_block(heap, split_block(mem, size));
        }

        mem->size |= USED;

        return mem;
}

//==============================================================================
/**
 * @brief  Function return memory heap of pointer.
 *
 * @param  heap         heap instance
 * @param  ptr          pointer
 *
 * @return Memory heap or NULL.
 */
//==============================================================================
static arena_t *arena_of(const _libc_heap_t *heap, const void *ptr)
{
        for (arena_t *arena = heap->arena; arena; arena = arena->next) {
                if ((ptr > (const void *)arena->first) and (ptr < (const void *)arena->end)) {
                        return arena;
                }
        }

        return NULL;
}

//==============================================================================
/**
 * @brief  Function return used block of pointer. Program is aborted if pointer
 *         does not point to used block.
 *
 * @param  arena        memory heap of pointer
 * @param  ptr          pointer
 *
 * @return Block or NULL.
 */
//==============================================================================
static struct mem *block_of(const arena_t *arena, const void *ptr)
{
        struct mem *mem = (struct mem *)(void *)((u8_t *)ptr - HDR_SIZE - GUARD_SIZE);

        if (((uintptr_t)ptr & (HEAP_ALIGN - 1)) or (mem < arena->first)) {
                printf("HEAP: illegal pointer\n");

        } else if (not(mem->size & USED)) {
                printf("HEAP: block unused\n");

        } else if ((data_size(mem) > (size_t)((u8_t *)arena->end - data_of(mem))) or
                (next_of(mem)->prev != mem) or (mem->prev and (next_of(mem->prev) != mem))) {
                printf("HEAP: invalid link\n");

        } else {
                return mem;
        }

        abort_now();

        return NULL;
}

//==============================================================================
/**
 * @brief  Function check consistency of heap (without lock).
 *
 * @param  heap         heap instance
 *
 * @return True if heap is consistent.
 */
//==============================================================================
static bool check_consistency(const _libc_heap_t *heap)
{
        size_t listed = 0;

        for (const arena_t *arena = heap->arena; arena; arena = arena->next) {
                const struct mem *prev = NULL;

                for (const struct mem *mem = arena->first; mem != arena->end; mem = next_of(mem)) {
                        HEAP_ASSERT(mem->prev == prev, "HEAP: element prev ptr invalid\n");
                        HEAP_ASSERT((ALIGN_SIZE(data_size(mem)) == data_size(mem)) and
                                        (next_of(mem) <= arena->end),
                                "HEAP: element size invalid\n");

                        if (mem->size & USED) {
                                if (not guard_check(mem)) {
                                        return false;
                                }

                        } else if (not arena->large) {
                                HEAP_ASSERT(not prev or (prev->size & USED),
                                        "HEAP: 2 element unused in row?\n");
                                listed++;

#if __LIBC_HEAP_OVERFLOW_CHECK__
                                for (size_t i = BLOCK_MIN; i < data_size(mem); i++) {
                                        HEAP_ASSERT(data_of(mem)[i] == __LIBC_HEAP_EMPTY_REGION_VALUE__,
                                                "HEAP: empty element overwritten\n");
                                }
#endif
                        }

                        prev = mem;
                }

                HEAP_ASSERT((arena->end->size == USED) and (arena->end->prev == prev),
                        "HEAP: end ptr sanity\n");
        }

        for (u32_t idx = 0; idx < LIST_COUNT; idx++) {
                const struct mem *last = NULL;
                const struct mem *mem = heap->list[idx];

                HEAP_ASSERT(not(heap->map[idx / 32] & (1u << (idx % 32))) == not mem,
                        "HEAP: invalid bitmap\n");

                for (; mem; mem = links_of(mem)->next) {
                        HEAP_ASSERT(not(mem->size & USED) and (list_index(data_size(mem)) == idx) and
                                        (links_of(mem)->prev == last) and (listed > 0),
                                "HEAP: invalid free list\n");
                        listed--;
                        last = mem;
                }
        }

        HEAP_ASSERT(listed == 0, "HEAP: free element not on list\n");

        return true;
}

//==============================================================================
/**
 * @brief  Create new heap.
 *
 * @param  alloc_block_size     minimal size of memory heap
 *
 * @return Heap instance or NULL.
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

        _libc_heap_t *heap = sys_zalloc(sizeof(*heap));
        if (heap) {
                atomic_flag_clear(&heap->futex);
                heap->alloc_block_size = ALIGN_SIZE(alloc_block_size);
        }

        return heap;
}

//==============================================================================
/**
 * @brief  Delete heap and release all memory.
 *
 * @param  heap         heap instance
 *
 * @return NULL.
 */
//==============================================================================
_libc_heap_t *_libc_heap_delete(_libc_heap_t *heap)
{
        if (heap) {
                arena_t *arena = heap->arena;
                while (arena) {
                        arena_t *next = arena->next;
                        sys_free(arena);
                        arena = next;
                }

                sys_free(heap);
        }

        return NULL;
}

//==============================================================================
/**
 * @brief  Release memory block.
 *
 * @param  heap         heap instance
 * @param  ptr          memory block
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

        arena_t *arena = arena_of(heap, ptr);
        struct mem *mem = arena ? block_of(arena, ptr) : NULL;

        if (mem and guard_check(mem)) {
                mem->size &= ~(size_t)USED;

                if (arena->large) {
                        arena_delete(heap, arena);

                } else {
                        /* join with the next free block */
                        struct mem *next = next_of(mem);
                        if (not(next->size & USED)) {
                                remove_block(heap, next);
                                mem->size += HDR_SIZE + next->size;
                                next_of(mem)->prev = mem;
                        }

                        /* join with the previous free block */
                        struct mem *prev = mem->prev;
                        if (prev and not(prev->size & USED)) {
                                remove_block(heap, prev);
                                prev->size += HDR_SIZE + mem->size;
                                next_of(prev)->prev = prev;
                                mem = prev;
                        }

                        fill_free(mem);
                        insert_block(heap, mem);

                        if (arena_is_empty(arena)) {
                                release_empty(heap, arena);
                        }
                }

#if __LIBC_HEAP_SANITY_CHECK__
                check_consistency(heap);
#endif
        }

        unprotect(heap);

        if (not arena) {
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
        if ((size > (SIZE_MAX / 4)) or (align > (SIZE_MAX / 4))) {
                return NULL;
        }

        size_t data = ALIGN_SIZE(max(size, BLOCK_MIN) + 2 * GUARD_SIZE);

        /*
         * Large block has own memory heap, see heap.c. Programs that selected
         * bigger allocation block size use common heaps.
         */
#if __LIBC_HEAP_LARGE_BLOCK_SIZE__ > 0
        bool large = (size >= __LIBC_HEAP_LARGE_BLOCK_SIZE__) and (size >= heap->alloc_block_size);
#else
        bool large = false;
#endif

        protect(heap);

        struct mem *mem = large ? NULL : take_block(heap, data, align);

        if (not mem) {
                size_t extra = 0;
                size_t area = data;

                if (large) {
                        /* single block shifted to aligned address */
                        extra = (align > HEAP_ALIGN) ? align : 0;

                } else {
                        size_t required = data + HDR_SIZE;
                        if (align > HEAP_ALIGN) {
                                required += align + SPLIT_MIN;
                        }

                        area = ((required / heap->alloc_block_size) + 1) * heap->alloc_block_size;
                }

                arena_t *arena = arena_new(area, extra);
                if (not arena and release_spare(heap)) {
                        arena = arena_new(area, extra);
                }

                if (arena) {
                        arena->large = large;

                        if (large and extra) {
                                uintptr_t start = (uintptr_t)data_of(arena->first) + GUARD_SIZE;
                                size_t shift = ((start + align - 1) & ~(uintptr_t)(align - 1)) - start;
                                arena->first = (struct mem *)(void *)((u8_t *)arena->first + shift);
                        }

                        arena_init(arena, area);
                        arena->next = heap->arena;
                        heap->arena = arena;

                        if (large) {
                                mem = arena->first;
                                mem->size |= USED;
                        } else {
                                fill_free(arena->first);
                                insert_block(heap, arena->first);
                                mem = take_block(heap, data, align);
                        }
                }
        }

        /* system has no memory: use free space of common memory heaps */
        if (not mem and large) {
                mem = take_block(heap, data, align);
        }

        void *ptr = NULL;

        if (mem) {
                guard_init(mem, size);
                ptr = data_of(mem) + GUARD_SIZE;

#if __LIBC_HEAP_SANITY_CHECK__
                check_consistency(heap);
#endif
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
 * @brief  Get used heap space (all memory heaps).
 *
 * @param  heap         heap instance
 *
 * @return Used bytes.
 */
//==============================================================================
size_t _libc_heap_get_used(_libc_heap_t *heap)
{
        size_t used = 0;

        if (heap) {
                protect(heap);
                for (arena_t *arena = heap->arena; arena; arena = arena->next) {
                        used += arena_used(arena);
                }
                unprotect(heap);
        }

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
        size_t size = 0;

        if (heap) {
                protect(heap);
                for (arena_t *arena = heap->arena; arena; arena = arena->next) {
                        size += (u8_t *)arena->end - (u8_t *)arena->first + HDR_SIZE;
                }
                unprotect(heap);
        }

        return size;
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
        size_t free = 0;

        if (heap) {
                protect(heap);
                for (arena_t *arena = heap->arena; arena; arena = arena->next) {
                        free += (u8_t *)arena->end - (u8_t *)arena->first - arena_used(arena);
                }
                unprotect(heap);
        }

        return free;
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

        size_t data = ALIGN_SIZE(max(size, BLOCK_MIN) + 2 * GUARD_SIZE);
        bool resized = false;
        protect(heap);

        arena_t *arena = arena_of(heap, ptr);
        struct mem *mem = arena ? block_of(arena, ptr) : NULL;

        if (mem and guard_check(mem)) {
                size_t current = data_size(mem);
                struct mem *next = next_of(mem);
                bool join = not(next->size & USED);
                size_t available = current + (join ? HDR_SIZE + data_size(next) : 0);

                if (arena->large) {
                        /* only small change, otherwise memory is wasted */
                        resized = (data <= current) and (data >= current - (current / 8));

                } else if (data <= available) {
                        resized = true;

#if __LIBC_HEAP_LARGE_BLOCK_SIZE__ > 0
                        /* growing large block is moved to own memory heap */
                        if ((data > current) and (size >= __LIBC_HEAP_LARGE_BLOCK_SIZE__) and
                                (size >= heap->alloc_block_size)) {
                                resized = false;
                        }
#endif
                        if (resized) {
                                if (join) {
                                        remove_block(heap, next);
                                        mem->size = available | USED;
                                        next_of(mem)->prev = mem;
                                }

                                if (data_size(mem) - data >= SPLIT_MIN) {
                                        struct mem *rest = split_block(mem, data);
                                        mem->size |= USED;
                                        fill_free(rest);
                                        insert_block(heap, rest);
                                }
                        }
                }

                if (resized) {
                        guard_init(mem, size);
                }

#if __LIBC_HEAP_SANITY_CHECK__
                check_consistency(heap);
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
 * @param  ptr          memory block
 *
 * @return Block size, 0 on error.
 */
//==============================================================================
size_t _libc_heap_get_block_size(_libc_heap_t *heap, void *ptr)
{
        if (not heap or not ptr) {
                return 0;
        }

        size_t size = 0;
        protect(heap);

        arena_t *arena = arena_of(heap, ptr);
        struct mem *mem = arena ? block_of(arena, ptr) : NULL;
        if (mem) {
#if __LIBC_HEAP_OVERFLOW_CHECK__
                size = mem->user_size;
#else
                size = data_size(mem);
#endif
        }

        unprotect(heap);

        return size;
}

//==============================================================================
/**
 * @brief  Check heap consistency.
 *
 * @param  heap         heap instance
 *
 * @return True if heap is consistent.
 */
//==============================================================================
bool _libc_heap_is_consistent(_libc_heap_t *heap)
{
        if (not heap) {
                return false;
        }

        protect(heap);
        bool consistent = check_consistency(heap);
        unprotect(heap);

        return consistent;
}

//==============================================================================
/**
 * @brief  Set minimal size of new memory heaps.
 *
 * @param  heap                 heap instance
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
        heap->alloc_block_size = ALIGN_SIZE(max(alloc_block_size, 64));
        unprotect(heap);

        return 0;
}

//==============================================================================
/**
 * @brief  Return unused memory to the system.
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

#endif /* __LIBC_HEAP_ALGORITHM__ == 2 */

/*==============================================================================
  End of file
==============================================================================*/
