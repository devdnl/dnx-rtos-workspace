/*==============================================================================
File    fpkg.c

Author  Daniel Zorychta

Brief   File package container.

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

/*==============================================================================
  FPKG container layout (all values little endian):

        0x00            "FPKG\n" + padding to 64 bytes
        0x40            u32 total file size
        0x44            file_descriptor_t + name (no NUL) + content  (4 B aligned)
        ...             next descriptors
        entries_offset  file_entry_t[number_of_files]                (4 B aligned)
        EOF-24          container_header_t (last field = CRC32 of entire file)

  Names are absolute paths ("/dir/file"). When FLAG_SORTED is set, entries are
  sorted by name (byte order, as strcmp()), which allows binary search and
  early termination of directory listing. Images without the flag (created by
  older mkfpkg.py) are handled by linear search.

  Compressed files (mkfpkg.py -c): descriptor flag FLAG_FILE_COMPRESSED,
  file_size is the size of uncompressed data, content (CRC32, encryption) is the
  stored data: u32 offsets[n + 1] of n blocks relative to the content
  (offsets[n]: size of stored data) and blocks. A block of the same size as
  uncompressed data is raw, a smaller one is compressed by FastLZ level 2. Block
  size (2^(bits 8..11) of the header flags) is the same for the whole image,
  marked by FLAG_COMPRESSED in the container header. One block buffer per
  container (block size + margin): compressed data is read to its end and
  decoded in place (mkfpkg.py checks each block).

  Identical files (mkfpkg.py -l): a file with descriptor flag FLAG_FILE_LINK
  has as content u32 address of the descriptor of the file holding the data
  (not a link, the same file_size); name and permissions are its own,
  file_crc32 covers the address.
==============================================================================*/

/*==============================================================================
  Include files
==============================================================================*/
#include "fpkg.h"
#include "fastlz2.h"
#include <dnx/misc.h>
#include <iso646.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

/*==============================================================================
  Local macros
==============================================================================*/
#define ALLOC_BUF_SIZE         8192

#define FPKG_CRC32_INIT        0xFFFFFFFF

#define FILE_DESCRIPTOR_MAGIC  0x43534446
#define FILE_ENTRY_MAGIC       0x544E4546
#define CONTAINER_HEADER_MAGIC 0x474B5046

#define SIGNATURE         "FPKG\n"
#define IMAGE_SIZE_OFFSET 64 /* u32 size of image after 64 B signature block */
#define FLAG_ENCRYPTED    (1 << 0)
#define FLAG_SORTED       (1 << 1)
#define FLAG_FILE_COMPRESSED (1 << 2) /* file descriptor: content compressed in blocks */
#define FLAG_FILE_LINK       (1 << 3) /* file descriptor: content is address of descriptor of identical file */
#define FLAG_COMPRESSED      (1 << 3) /* container header: compressed files, block size 2^(bits 8..11) */

#define BLOCK_SHIFT_POS     8
#define BLOCK_SHIFT_MASK    0xF
#define BLOCK_SHIFT_MIN     9                    /* 512 B */
#define BLOCK_SHIFT_MAX     15                   /* 32 KiB */
#define BLOCK_MARGIN(size)  (((size) >> 5) + 16) /* in-place decoding, the same as in mkfpkg.py */
#define NO_BLOCK            UINT32_MAX

#define is_encrypted(self)     ((self)->flags & FLAG_ENCRYPTED)
#define is_sorted(self)        ((self)->flags & FLAG_SORTED)

#define NAME_BUF_LEN           512
#define MAX_PATH_LEN           (NAME_BUF_LEN - 2)      /* place for '/' and '\0' */

/*==============================================================================
  Local object types
==============================================================================*/
typedef struct {
        uint32_t magic;
        uint32_t crc32;
        uint32_t file_name_len;
        uint32_t file_name_crc32;
        uint32_t file_size;
        uint32_t file_crc32;
        uint32_t content_prng_seed;
        uint32_t flags;
        /* followed by name (file_name_len bytes) and content (file_size bytes) */
} file_descriptor_t;

typedef struct {
        uint32_t magic;
        uint32_t crc32;
        uint32_t file_descriptor_address;
        uint32_t reserved;
} file_entry_t;

typedef struct {
        uint32_t magic;
        uint32_t crc32;
        uint32_t prng_seed;
        uint32_t number_of_files;
        uint32_t flags;
        uint32_t file_crc32;
} container_header_t;

typedef struct {
        uint32_t index;
        file_entry_t entry;
        file_descriptor_t desc;
        bool is_dir;
} item_t;

struct fpkg {
        FILE *file;
        uint32_t file_size;
        uint32_t entries_offset;
        uint32_t prng_seed;
        uint32_t number_of_files;
        uint32_t flags;
        char tmp[NAME_BUF_LEN];
        uint8_t *block_buf;   /* decoded block (block size + margin), NULL: no compressed files */
        uint32_t block_shift; /* block size = 1 << block_shift */
        uint32_t block_file;  /* content offset of file of decoded block */
        uint32_t block_num;   /* decoded block, NO_BLOCK: none */
        uint32_t block_len;   /* size of decoded block */
};

struct fpkg_file {
        fpkg_t *self;
        uint32_t size;
        uint32_t seek;
        uint32_t content_prng_seed;
        uint32_t current_seed;
        uint32_t content_offset;
        bool compressed;
};

struct fpkg_dir {
        fpkg_t *self;
        char *root;             /* directory path with trailing '/' */
        char *item_name;        /* last returned item */
        uint32_t root_len;
        uint32_t start;         /* first entry that can belong to directory */
        uint32_t seek;
};

/*==============================================================================
  Local function prototypes
==============================================================================*/
static uint32_t prng(uint32_t *seed);
static void xcrypt(void *buf, uint32_t buflen, uint32_t *seed);
static uint32_t calc_CRC32(const void *buf, uint32_t buflen, uint32_t init);
static char *str_dup(const char *str);
static int read_at(fpkg_t *self, uint32_t offset, void *buf, size_t len);
static int read_image_info(fpkg_t *self);
static int read_container_header(fpkg_t *self, container_header_t *hdr);
static int read_file_entry(fpkg_t *self, uint32_t n, file_entry_t *entry);
static int read_file_descriptor(fpkg_t *self, const file_entry_t *entry, file_descriptor_t *desc);
static int read_file_descriptor_name(fpkg_t *self, const file_entry_t *entry, const file_descriptor_t *desc,
        char *buf, size_t buf_len, bool *truncated);
static int read_item(fpkg_t *self, uint32_t n, file_entry_t *entry, file_descriptor_t *desc, bool *truncated);
static int normalize_path(const char *path, size_t *key_len);
static int lookup(fpkg_t *self, const char *key, size_t key_len, item_t *item);
static int dir_next(fpkg_dir_t *dir, fpkg_dirent_t *dirent);
static bool is_file_valid(fpkg_t *self);
static bool is_container_header_valid(const container_header_t *hdr);
static bool is_file_entry_valid(const fpkg_t *self, const file_entry_t *file_entry);
static bool is_file_descriptor_valid(const fpkg_t *self, const file_entry_t *file_entry,
        const file_descriptor_t *file_desc);
static int read_content(fpkg_t *self, const fpkg_file_t *file, uint32_t pos, void *buf, uint32_t len);
static int compressed_file_size(fpkg_t *self, const fpkg_file_t *file, uint32_t *stored);
static int load_block(fpkg_t *self, const fpkg_file_t *file, uint32_t blk);
static int resolve_link(fpkg_t *self, file_entry_t *entry, file_descriptor_t *desc);

/*==============================================================================
  Function definitions
==============================================================================*/
//==============================================================================
/**
 * @brief  Open container. Container header is always checked.
 *
 * @param  path         container path
 * @param  validate     full check (CRC of image, entries, names, content, order)
 *
 * @return Container instance or NULL.
 */
//==============================================================================
fpkg_t *fpkg__open(const char *path, bool validate)
{
        if (not path) {
                return NULL;
        }

        fpkg_t *self = calloc(1, sizeof(*self));
        if (not self) {
                return NULL;
        }

        self->file = fopen(path, "rb");
        if (not self->file) {
                return fpkg__close(self);
        }

        if (read_image_info(self) != 0) {
                return fpkg__close(self);
        }

        if (validate and not is_file_valid(self)) {
                return fpkg__close(self);
        }

        return self;
}

//==============================================================================
/**
 * @brief  Close container.
 *
 * @param  self         container instance
 *
 * @return NULL.
 */
//==============================================================================
fpkg_t *fpkg__close(fpkg_t *self)
{
        if (not self) {
                return NULL;
        }

        if (self->file) {
                fclose(self->file);
        }

        free(self->block_buf);
        free(self);

        return NULL;
}

//==============================================================================
/**
 * @brief  Return number of files in container.
 *
 * @param  self                 container instance
 *
 * @return Number of files or -1 on error.
 */
//==============================================================================
int fpkg__get_number_of_files(fpkg_t *self)
{
        if (not self) {
                return -1;
        }

        return cast(int, self->number_of_files);
}

//==============================================================================
/**
 * @brief  Check that container is consistent (full check).
 *
 * @param  self         container instance
 *
 * @return True if file is valid, otherwise false.
 */
//==============================================================================
bool fpkg__is_valid(fpkg_t *self)
{
        return self and is_file_valid(self);
}

//==============================================================================
/**
 * @brief  Open directory.
 *
 * @param  self         container instance
 * @param  dirname      directory path ("/" is root)
 *
 * @return Dir representation object or NULL (not exists, not a directory).
 */
//==============================================================================
fpkg_dir_t *fpkg__diropen(fpkg_t *self, const char *dirname)
{
        if (not self or not dirname) {
                return NULL;
        }

        size_t key_len;
        if (normalize_path(dirname, &key_len) != 0) {
                return NULL;
        }

        item_t item;
        if ((lookup(self, dirname, key_len, &item) != 0) or not item.is_dir) {
                return NULL;
        }

        fpkg_dir_t *dir = calloc(1, sizeof(*dir));
        if (not dir) {
                return NULL;
        }

        dir->self = self;
        dir->root = malloc(key_len + 2);
        dir->item_name = str_dup("");

        if (not dir->root or not dir->item_name) {
                return fpkg__dirclose(dir);
        }

        memcpy(dir->root, dirname, key_len);
        dir->root[key_len] = '/';
        dir->root[key_len + 1] = '\0';
        dir->root_len = key_len + 1;
        dir->start = item.index;
        dir->seek = item.index;

        return dir;
}

//==============================================================================
/**
 * @brief  Close directory.
 *
 * @param  dir          Dir representation object.
 *
 * @return NULL.
 */
//==============================================================================
fpkg_dir_t *fpkg__dirclose(fpkg_dir_t *dir)
{
        if (not dir) {
                return NULL;
        }

        free(dir->root);
        free(dir->item_name);
        free(dir);

        return NULL;
}

//==============================================================================
/**
 * @brief  Read next directory item.
 *
 * @param  dir          Dir representation object.
 * @param  dirent       item
 *
 * @return FPKG_OK, FPKG_END_OF_DIR or one of FPKG_ERR_*.
 */
//==============================================================================
int fpkg__readdir(fpkg_dir_t *dir, fpkg_dirent_t *dirent)
{
        if (not dir or not dir->self or not dirent) {
                return FPKG_ERR_ARG;
        }

        return dir_next(dir, dirent);
}

//==============================================================================
/**
 * @brief  Start directory listing from beginning.
 *
 * @param  dir          Dir representation object.
 */
//==============================================================================
void fpkg__rewinddir(fpkg_dir_t *dir)
{
        if (dir) {
                dir->seek = dir->start;
                dir->item_name[0] = '\0';
        }
}

//==============================================================================
/**
 * @brief  Open file.
 *
 * @param  self         container instance
 * @param  filename     filename (full path)
 *
 * @return File representation object or NULL (not exists, directory).
 */
//==============================================================================
fpkg_file_t *fpkg__fopen(fpkg_t *self, const char *filename)
{
        if (not self or not filename) {
                return NULL;
        }

        size_t key_len;
        if (normalize_path(filename, &key_len) != 0) {
                return NULL;
        }

        item_t item;
        if ((lookup(self, filename, key_len, &item) != 0) or item.is_dir) {
                return NULL;
        }

        /* data of file (descriptor of identical file for link) */
        if (resolve_link(self, &item.entry, &item.desc) != 0) {
                return NULL;
        }

        fpkg_file_t *file = malloc(sizeof(*file));
        if (file) {
                file->content_offset = item.entry.file_descriptor_address + sizeof(file_descriptor_t)
                                     + item.desc.file_name_len;
                file->content_prng_seed = item.desc.content_prng_seed;
                file->current_seed = item.desc.content_prng_seed;
                file->size = item.desc.file_size;
                file->seek = 0;
                file->self = self;
                file->compressed = item.desc.flags & FLAG_FILE_COMPRESSED;

                uint32_t stored;
                if (file->compressed and (compressed_file_size(self, file, &stored) != 0)) {
                        file = fpkg__fclose(file);
                }
        }

        return file;
}

//==============================================================================
/**
 * @brief  Close file.
 *
 * @param  file         File representation object.
 *
 * @return NULL.
 */
//==============================================================================
fpkg_file_t *fpkg__fclose(fpkg_file_t *file)
{
        free(file);

        return NULL;
}

//==============================================================================
/**
 * @brief  Set file position. Position beyond end of file is limited to file
 *         size, negative position is an error (position is not changed).
 *
 * Keystream byte depends only on 8 LSB of LCG state (modulus 2^32), and these
 * bits have period 256, so seed is advanced by (distance mod 256) steps.
 *
 * @param  file         File representation object.
 * @param  seek         offset
 * @param  mode         mode
 *
 * @return On success 0 is returned, otherwise -1.
 */
//==============================================================================
int fpkg__fseek(fpkg_file_t *file, int32_t seek, fpkg_seek_mode_t mode)
{
        if (not file or not file->self) {
                return -1;
        }

        int64_t pos;

        switch (mode) {
        case fpkg_seek_mode__set: pos = seek; break;
        case fpkg_seek_mode__cur: pos = cast(int64_t, file->seek) + seek; break;
        case fpkg_seek_mode__end: pos = cast(int64_t, file->size) + seek; break;
        default: return -1;
        }

        if (pos < 0) {
                return -1;
        }

        uint32_t new_seek = (pos > file->size) ? file->size : cast(uint32_t, pos);

        if (is_encrypted(file->self)) {
                uint32_t n;

                if (new_seek >= file->seek) {
                        n = new_seek - file->seek;
                } else {
                        file->current_seed = file->content_prng_seed;
                        n = new_seek;
                }

                for (n &= 0xFF; n > 0; n--) {
                        prng(&file->current_seed);
                }
        }

        file->seek = new_seek;

        return 0;
}

//==============================================================================
/**
 * @brief  Return file position.
 *
 * @param  file         File representation object.
 *
 * @return Position or -1 on error.
 */
//==============================================================================
int32_t fpkg__ftell(fpkg_file_t *file)
{
        if (not file) {
                return -1;
        }

        return cast(int32_t, file->seek);
}

//==============================================================================
/**
 * @brief  Read file.
 *
 * @param  file         File representation object.
 * @param  dst          destination
 * @param  count        number of bytes
 *
 * @return Number of read bytes.
 */
//==============================================================================
size_t fpkg__fread(fpkg_file_t *file, void *dst, uint32_t count)
{
        if (not file or not file->self or not dst or not count) {
                return 0;
        }

        uint32_t len = min(file->size - file->seek, count);
        if (len == 0) {
                return 0;
        }

        if (file->compressed) {
                fpkg_t *self = file->self;
                uint8_t *out = dst;
                uint32_t n = 0;

                while (n < len) {
                        uint32_t pos = file->seek + n;
                        uint32_t blk = pos >> self->block_shift;

                        if (load_block(self, file, blk) != 0) {
                                break;
                        }

                        uint32_t offset = pos - (blk << self->block_shift);
                        uint32_t part = min(len - n, self->block_len - offset);

                        memcpy(out + n, self->block_buf + offset, part);
                        n += part;
                }

                file->seek += n;

                return n;
        }

        FILE *f = file->self->file;

        if (fseek(f, cast(long, file->content_offset + file->seek), SEEK_SET) != 0) {
                return 0;
        }

        size_t n = fread(dst, 1, len, f);

        if (is_encrypted(file->self)) {
                xcrypt(dst, n, &file->current_seed);
        }

        file->seek += n;

        return n;
}

//==============================================================================
/**
 * @brief  File or directory statistics.
 *
 * @param  self         container instance
 * @param  filename     path
 * @param  stat         file info
 *
 * @return On success 0 is returned, otherwise -1.
 */
//==============================================================================
int fpkg__stat(fpkg_t *self, const char *filename, fpkg_stat_t *stat)
{
        if (not self or not filename or not stat) {
                return -1;
        }

        size_t key_len;
        if (normalize_path(filename, &key_len) != 0) {
                return -1;
        }

        item_t item;
        if (lookup(self, filename, key_len, &item) != 0) {
                return -1;
        }

        stat->dir = item.is_dir;
        stat->size = item.is_dir ? 0 : item.desc.file_size;

        return 0;
}

//==============================================================================
/**
 * @brief  File statistics.
 *
 * @param  file         File representation object.
 * @param  stat         file info
 *
 * @return On success 0 is returned, otherwise -1.
 */
//==============================================================================
int fpkg__fstat(fpkg_file_t *file, fpkg_stat_t *stat)
{
        if (not file or not file->self or not stat) {
                return -1;
        }

        stat->size = file->size;
        stat->dir = false;

        return 0;
}

//==============================================================================
/**
 * @brief  Calculate CRC32.
 */
//==============================================================================
static uint32_t calc_CRC32(const void *buf, uint32_t buflen, uint32_t init)
{
        const uint8_t *b = buf;

        uint32_t crc = init;

        while (buflen--) {

                crc = crc ^ *b++;

                for (int shift = 7; shift >= 0; shift--) {
                        uint32_t mask = -(crc & 1);
                        crc = (crc >> 1) ^ (0xEDB88320 & mask);
                }
        }

        return ~crc;
}

//==============================================================================
/**
 * @brief Function returns a pseudo-random integer (LCG, modulus 2^32).
 */
//==============================================================================
static uint32_t prng(uint32_t *seed)
{
        *seed = (UINT32_C(1103515245) * *seed) + UINT32_C(12345);

        return *seed;
}

//==============================================================================
/**
 * @brief  Function encode/decode selected block.
 */
//==============================================================================
static void xcrypt(void *buf, uint32_t buflen, uint32_t *seed)
{
        uint8_t *blk = buf;

        while (buflen > 0) {
                *blk = *blk ^ cast(uint8_t, prng(seed));
                blk++;
                buflen--;
        }
}

//==============================================================================
/**
 * @brief  Duplicate string (portable strdup()).
 */
//==============================================================================
static char *str_dup(const char *str)
{
        size_t len = strlen(str) + 1;

        char *dup = malloc(len);
        if (dup) {
                memcpy(dup, str, len);
        }

        return dup;
}

//==============================================================================
/**
 * @brief  Read exact number of bytes from selected offset.
 *
 * @return On success 0 is returned, otherwise -1.
 */
//==============================================================================
static int read_at(fpkg_t *self, uint32_t offset, void *buf, size_t len)
{
        clearerr(self->file);

        if (fseek(self->file, cast(long, offset), SEEK_SET) != 0) {
                return -1;
        }

        if (len == 0) {
                return 0;
        }

        if ((fread(buf, 1, len, self->file) != len) or ferror(self->file)) {
                return -1;
        }

        return 0;
}

//==============================================================================
/**
 * @brief  Read and check container header, compute image geometry.
 *
 * @return On success 0 is returned, otherwise -1.
 */
//==============================================================================
static int read_image_info(fpkg_t *self)
{
        if (fseek(self->file, 0, SEEK_END) != 0) {
                return -1;
        }

        long size = ftell(self->file);

        if ((size < cast(long, IMAGE_SIZE_OFFSET + sizeof(uint32_t))) or
                (cast(uint64_t, size) > UINT32_MAX)) {
                return -1;
        }

        /* image size from header: image can be smaller than file (partition) */
        char signature[sizeof(SIGNATURE) - 1];
        uint32_t image_size;

        if ((read_at(self, 0, signature, sizeof(signature)) != 0) or
                (read_at(self, IMAGE_SIZE_OFFSET, &image_size, sizeof(image_size)) != 0) or
                (memcmp(signature, SIGNATURE, sizeof(signature)) != 0) or
                (image_size < IMAGE_SIZE_OFFSET + sizeof(uint32_t) + sizeof(container_header_t)) or
                (image_size > cast(uint32_t, size))) {
                return -1;
        }

        self->file_size = image_size;

        container_header_t header;
        if (read_container_header(self, &header) != 0) {
                return -1;
        }

        if (not is_container_header_valid(&header)) {
                return -1;
        }

        uint64_t tables_size = sizeof(container_header_t)
                             + (cast(uint64_t, header.number_of_files) * sizeof(file_entry_t));

        if ((tables_size > self->file_size) or (header.number_of_files > INT32_MAX)) {
                return -1;
        }

        self->entries_offset = self->file_size - cast(uint32_t, tables_size);
        self->prng_seed = header.prng_seed;
        self->number_of_files = header.number_of_files;
        self->flags = header.flags;

        if (self->flags & FLAG_COMPRESSED) {
                uint32_t shift = (self->flags >> BLOCK_SHIFT_POS) & BLOCK_SHIFT_MASK;

                if ((shift < BLOCK_SHIFT_MIN) or (shift > BLOCK_SHIFT_MAX)) {
                        return -1;
                }

                uint32_t block_size = 1UL << shift;

                self->block_shift = shift;
                self->block_num = NO_BLOCK;
                self->block_buf = malloc(block_size + BLOCK_MARGIN(block_size));

                if (not self->block_buf) {
                        return -1;
                }
        }

        return 0;
}

//==============================================================================
/**
 * @brief  Read container header.
 *
 * @return On success 0 is returned, otherwise -1.
 */
//==============================================================================
static int read_container_header(fpkg_t *self, container_header_t *hdr)
{
        if (read_at(self, self->file_size - sizeof(container_header_t), hdr, sizeof(*hdr)) != 0) {
                return -1;
        }

        if (hdr->prng_seed != 0) {
                uint32_t seed = hdr->prng_seed + 1;
                hdr->number_of_files ^= prng(&seed);

                seed = hdr->prng_seed + 2;
                hdr->flags ^= prng(&seed);
        }

        return 0;
}

//==============================================================================
/**
 * @brief  Read n-th file entry.
 *
 * @return On success 0 is returned, otherwise -1.
 */
//==============================================================================
static int read_file_entry(fpkg_t *self, uint32_t n, file_entry_t *entry)
{
        if (read_at(self, self->entries_offset + (sizeof(file_entry_t) * n), entry, sizeof(*entry)) != 0) {
                return -1;
        }

        if (is_encrypted(self)) {
                uint32_t seed = self->prng_seed + n;
                xcrypt(entry, sizeof(*entry), &seed);
        }

        return 0;
}

//==============================================================================
/**
 * @brief  Read file descriptor.
 *
 * @return On success 0 is returned, otherwise -1.
 */
//==============================================================================
static int read_file_descriptor(fpkg_t *self, const file_entry_t *entry, file_descriptor_t *desc)
{
        if (read_at(self, entry->file_descriptor_address, desc, sizeof(*desc)) != 0) {
                return -1;
        }

        if (is_encrypted(self)) {
                uint32_t seed = self->prng_seed;
                xcrypt(desc, sizeof(*desc), &seed);
        }

        return 0;
}

//==============================================================================
/**
 * @brief  Read file name (NUL terminated). Name longer than buffer is
 *         truncated and reported by truncated flag.
 *
 * @return On success 0 is returned, otherwise -1 (buffer content undefined).
 */
//==============================================================================
static int read_file_descriptor_name(fpkg_t *self, const file_entry_t *entry, const file_descriptor_t *desc,
        char *buf, size_t buf_len, bool *truncated)
{
        size_t name_len = desc->file_name_len;
        *truncated = false;

        if (name_len > (buf_len - 1)) {
                name_len = buf_len - 1;
                *truncated = true;
        }

        if (read_at(self, entry->file_descriptor_address + sizeof(file_descriptor_t), buf, name_len) != 0) {
                buf[0] = '\0';
                return -1;
        }

        if (is_encrypted(self)) {
                uint32_t seed = desc->content_prng_seed;
                xcrypt(buf, name_len, &seed);
        }

        buf[name_len] = '\0';

        return 0;
}

//==============================================================================
/**
 * @brief  Read entry, descriptor and name (to self->tmp) of n-th item.
 *
 * @return On success 0 is returned, otherwise -1.
 */
//==============================================================================
static int read_item(fpkg_t *self, uint32_t n, file_entry_t *entry, file_descriptor_t *desc, bool *truncated)
{
        if (read_file_entry(self, n, entry) != 0) {
                return -1;
        }

        if (read_file_descriptor(self, entry, desc) != 0) {
                return -1;
        }

        return read_file_descriptor_name(self, entry, desc, self->tmp, sizeof(self->tmp), truncated);
}

//==============================================================================
/**
 * @brief  Compute search key length: trailing slashes are ignored, so "/dir/"
 *         and "/dir" are the same object, and "/" is the root (length 0).
 *
 * @return On success 0 is returned, otherwise -1 (path too long).
 */
//==============================================================================
static int normalize_path(const char *path, size_t *key_len)
{
        size_t len = strlen(path);

        while ((len > 0) and (path[len - 1] == '/')) {
                len--;
        }

        if (len > MAX_PATH_LEN) {
                return -1;
        }

        *key_len = len;

        return 0;
}

//==============================================================================
/**
 * @brief  Compare entry name with key (+ optional trailing '/'). Bytes are
 *         compared as unsigned (as strcmp()).
 *
 * @return <0, 0, >0 as strcmp().
 */
//==============================================================================
static int name_cmp(const char *name, bool truncated, const char *key, size_t key_len, bool slash)
{
        size_t total = key_len + (slash ? 1 : 0);

        for (size_t i = 0; i < total; i++) {
                uint8_t k = (i < key_len) ? cast(uint8_t, key[i]) : '/';
                uint8_t n = cast(uint8_t, name[i]);

                if (n != k) {
                        return (n < k) ? -1 : 1;
                }
        }

        return (name[total] or truncated) ? 1 : 0;
}

//==============================================================================
/**
 * @brief  Check if name is located in directory key ("key/...").
 */
//==============================================================================
static bool is_in_dir(const char *name, const char *key, size_t key_len)
{
        return (strncmp(name, key, key_len) == 0) and (name[key_len] == '/');
}

//==============================================================================
/**
 * @brief  Find first entry that is not less than key (lower bound).
 *
 * @return On success 0 is returned, otherwise -1.
 */
//==============================================================================
static int lower_bound(fpkg_t *self, uint32_t lo, const char *key, size_t key_len, bool slash, uint32_t *idx)
{
        uint32_t hi = self->number_of_files;

        while (lo < hi) {
                uint32_t mid = lo + (hi - lo) / 2;

                file_entry_t entry;
                file_descriptor_t desc;
                bool trunc;
                if (read_item(self, mid, &entry, &desc, &trunc) != 0) {
                        return -1;
                }

                if (name_cmp(self->tmp, trunc, key, key_len, slash) < 0) {
                        lo = mid + 1;
                } else {
                        hi = mid;
                }
        }

        *idx = lo;

        return 0;
}

//==============================================================================
/**
 * @brief  Binary search of file or directory (sorted images only).
 *
 * @return On success 0 is returned, otherwise -1.
 */
//==============================================================================
static int lookup_sorted(fpkg_t *self, const char *key, size_t key_len, item_t *item)
{
        bool trunc;
        uint32_t i;

        if (lower_bound(self, 0, key, key_len, false, &i) != 0) {
                return -1;
        }

        if (i < self->number_of_files) {
                if (read_item(self, i, &item->entry, &item->desc, &trunc) != 0) {
                        return -1;
                }

                if (name_cmp(self->tmp, trunc, key, key_len, false) == 0) {
                        item->index = i;
                        item->is_dir = false;
                        return 0;
                }
        }

        // "key/" > "key", so directory content cannot be located before i
        if (lower_bound(self, i, key, key_len, true, &i) != 0) {
                return -1;
        }

        if (i < self->number_of_files) {
                if (read_item(self, i, &item->entry, &item->desc, &trunc) != 0) {
                        return -1;
                }

                if (is_in_dir(self->tmp, key, key_len)) {
                        item->index = i;
                        item->is_dir = true;
                        return 0;
                }
        }

        return -1;
}

//==============================================================================
/**
 * @brief  Linear search of file or directory (unsorted images). Name is read
 *         only if length (and CRC for files) match.
 *
 * @return On success 0 is returned, otherwise -1.
 */
//==============================================================================
static int lookup_linear(fpkg_t *self, const char *key, size_t key_len, item_t *item)
{
        uint32_t key_crc = calc_CRC32(key, cast(uint32_t, key_len), FPKG_CRC32_INIT);

        for (uint32_t i = 0; i < self->number_of_files; i++) {

                if (read_file_entry(self, i, &item->entry) != 0) {
                        return -1;
                }

                if (read_file_descriptor(self, &item->entry, &item->desc) != 0) {
                        return -1;
                }

                bool exact = (item->desc.file_name_len == key_len);
                bool longer = (item->desc.file_name_len > (key_len + 1));

                if (exact and (item->desc.file_name_crc32 != key_crc)) {
                        continue;
                }

                if (not exact and not longer) {
                        continue;
                }

                bool trunc;
                if (read_file_descriptor_name(self, &item->entry, &item->desc, self->tmp, sizeof(self->tmp),
                                &trunc) != 0) {
                        return -1;
                }

                if (exact and (memcmp(self->tmp, key, key_len) == 0)) {
                        item->index = i;
                        item->is_dir = false;
                        return 0;
                }

                if (longer and is_in_dir(self->tmp, key, key_len)) {
                        item->index = i;
                        item->is_dir = true;
                        return 0;
                }
        }

        return -1;
}

//==============================================================================
/**
 * @brief  Find file or directory. Root (key_len == 0) always exists.
 *
 * @param  self         container instance
 * @param  key          path (first key_len characters are used)
 * @param  key_len      key length
 * @param  item         found item (for directory: index of first entry)
 *
 * @return On success 0 is returned, otherwise -1.
 */
//==============================================================================
static int lookup(fpkg_t *self, const char *key, size_t key_len, item_t *item)
{
        if (key_len == 0) {
                item->index = 0;
                item->is_dir = true;
                return 0;
        }

        if (is_sorted(self)) {
                return lookup_sorted(self, key, key_len, item);
        } else {
                return lookup_linear(self, key, key_len, item);
        }
}

//==============================================================================
/**
 * @brief  Find next directory item. Duplicated subdirectory names are skipped
 *         only if they are adjacent (always true for sorted images).
 *
 * @return FPKG_OK, FPKG_END_OF_DIR or one of FPKG_ERR_*.
 */
//==============================================================================
static int dir_next(fpkg_dir_t *dir, fpkg_dirent_t *dirent)
{
        fpkg_t *self = dir->self;

        while (dir->seek < self->number_of_files) {

                file_entry_t entry;
                file_descriptor_t desc;
                bool trunc;
                if (read_item(self, dir->seek, &entry, &desc, &trunc) != 0) {
                        return FPKG_ERR_IO;
                }

                dir->seek++;

                if (strncmp(self->tmp, dir->root, dir->root_len) != 0) {
                        if (is_sorted(self)) {
                                // sorted: directory content is contiguous
                                dir->seek = self->number_of_files;
                                break;
                        }
                        continue;
                }

                char *item_name = self->tmp + dir->root_len;

                char *slash = strchr(item_name, '/');
                if (slash) {
                        *slash = '\0';
                } else if (trunc) {
                        continue;       // name cannot be represented
                }

                if ((item_name[0] == '\0') or (strcmp(item_name, dir->item_name) == 0)) {
                        continue;
                }

                char *name = str_dup(item_name);
                if (not name) {
                        dir->seek--;
                        return FPKG_ERR_NOMEM;
                }

                free(dir->item_name);
                dir->item_name = name;

                dirent->name = dir->item_name;
                dirent->dir = (slash != NULL);
                dirent->size = slash ? 0 : desc.file_size;

                return FPKG_OK;
        }

        return FPKG_END_OF_DIR;
}

//==============================================================================
/**
 * @brief  Calculate CRC32 of image region (optionally decoded).
 *
 * @return On success 0 is returned, otherwise -1.
 */
//==============================================================================
static int region_crc32(fpkg_t *self, uint32_t offset, uint32_t len, uint32_t seed, bool decrypt,
        uint8_t *buf, uint32_t buflen, uint32_t *crc_out)
{
        uint32_t crc = ~FPKG_CRC32_INIT;

        if (read_at(self, offset, buf, 0) != 0) {
                return -1;
        }

        while (len > 0) {
                uint32_t n = min(len, buflen);

                if ((fread(buf, 1, n, self->file) != n) or ferror(self->file)) {
                        return -1;
                }

                if (decrypt) {
                        xcrypt(buf, n, &seed);
                }

                crc = calc_CRC32(buf, n, ~crc);
                len -= n;
        }

        *crc_out = crc;

        return 0;
}

//==============================================================================
/**
 * @brief  Full image check: CRC of entire image, entries, descriptors, names,
 *         content and (for sorted images) order of names.
 *
 * @param  self         container instance (geometry already read)
 *
 * @return True if file is valid, false if not.
 */
//==============================================================================
static bool is_file_valid(fpkg_t *self)
{
        uint8_t *buf = malloc(ALLOC_BUF_SIZE);
        char *prev = malloc(NAME_BUF_LEN);

        bool valid = (buf and prev);
        bool prev_trunc = false;
        uint32_t crc;

        if (valid) {
                valid = (region_crc32(self, 0, self->file_size - sizeof(uint32_t), 0, false,
                                buf, ALLOC_BUF_SIZE, &crc) == 0);
        }

        if (valid) {
                uint32_t file_crc;
                valid = (fread(&file_crc, sizeof(file_crc), 1, self->file) == 1) and (file_crc == crc);
        }

        for (uint32_t i = 0; valid and (i < self->number_of_files); i++) {

                file_entry_t entry;
                file_descriptor_t desc;

                valid = (read_file_entry(self, i, &entry) == 0)
                    and is_file_entry_valid(self, &entry)
                    and (read_file_descriptor(self, &entry, &desc) == 0)
                    and is_file_descriptor_valid(self, &entry, &desc);

                if (not valid) {
                        break;
                }

                uint32_t name_offset = entry.file_descriptor_address + sizeof(file_descriptor_t);

                fpkg_file_t file = {
                        .self = self,
                        .size = desc.file_size,
                        .content_prng_seed = desc.content_prng_seed,
                        .content_offset = name_offset + desc.file_name_len,
                        .compressed = desc.flags & FLAG_FILE_COMPRESSED,
                };

                uint32_t content_size = (desc.flags & FLAG_FILE_LINK) ? sizeof(uint32_t) : desc.file_size;

                if (desc.flags & FLAG_FILE_LINK) {
                        file_entry_t data_entry = entry;
                        file_descriptor_t data_desc = desc;
                        valid = (resolve_link(self, &data_entry, &data_desc) == 0);
                }

                if (file.compressed) {
                        valid = (compressed_file_size(self, &file, &content_size) == 0);
                }

                valid = valid and
                        (region_crc32(self, name_offset, desc.file_name_len, desc.content_prng_seed,
                                 is_encrypted(self), buf, ALLOC_BUF_SIZE, &crc) == 0) and
                        (crc == desc.file_name_crc32) and
                        (region_crc32(self, name_offset + desc.file_name_len, content_size,
                                 desc.content_prng_seed, is_encrypted(self), buf, ALLOC_BUF_SIZE,
                                 &crc) == 0) and
                        (crc == desc.file_crc32);

                /* all blocks can be decoded */
                for (uint32_t blk = 0; valid and file.compressed and ((blk << self->block_shift) < file.size);
                        blk++) {
                        valid = (load_block(self, &file, blk) == 0);
                }

                if (valid and is_sorted(self)) {
                        bool trunc;
                        valid = (read_file_descriptor_name(self, &entry, &desc, self->tmp, sizeof(self->tmp),
                                        &trunc) == 0);

                        if (valid and (i > 0)) {
                                int cmp = strcmp(prev, self->tmp);

                                // wrong order or duplicated name
                                valid = (cmp < 0) or ((cmp == 0) and (prev_trunc or trunc));
                        }

                        if (valid) {
                                strcpy(prev, self->tmp);
                                prev_trunc = trunc;
                        }
                }
        }

        free(prev);
        free(buf);

        return valid;
}

//==============================================================================
/**
 * @brief  Function check if container header is coherent.
 */
//==============================================================================
static bool is_container_header_valid(const container_header_t *hdr)
{
        bool valid = false;

        uint32_t crc = calc_CRC32(&hdr->prng_seed,
                sizeof(*hdr) - offsetof(container_header_t, prng_seed) - sizeof(hdr->file_crc32),
                FPKG_CRC32_INIT);

        if ((hdr->magic == CONTAINER_HEADER_MAGIC) and (hdr->crc32 == crc)) {

                if (hdr->prng_seed != 0) {
                        valid = (hdr->flags & FLAG_ENCRYPTED);
                } else {
                        valid = not (hdr->flags & FLAG_ENCRYPTED);
                }
        }

        return valid;
}

//==============================================================================
/**
 * @brief  Check file entry coherency (magic, CRC, descriptor bounds).
 */
//==============================================================================
static bool is_file_entry_valid(const fpkg_t *self, const file_entry_t *file_entry)
{
        uint32_t crc = calc_CRC32(&file_entry->file_descriptor_address,
                sizeof(*file_entry) - offsetof(file_entry_t, file_descriptor_address), FPKG_CRC32_INIT);

        uint64_t desc_end = cast(uint64_t, file_entry->file_descriptor_address) + sizeof(file_descriptor_t);

        return ((file_entry->magic == FILE_ENTRY_MAGIC) and (file_entry->crc32 == crc) and
                (desc_end <= self->entries_offset));
}

//==============================================================================
/**
 * @brief  Check file descriptor coherency (magic, CRC, name/content bounds).
 */
//==============================================================================
static bool is_file_descriptor_valid(const fpkg_t *self, const file_entry_t *file_entry,
        const file_descriptor_t *file_desc)
{
        uint32_t crc = calc_CRC32(&file_desc->file_name_len,
                sizeof(*file_desc) - offsetof(file_descriptor_t, file_name_len), FPKG_CRC32_INIT);

        /* compressed file: size of stored content is checked by compressed_file_size() */
        uint32_t content_size = (file_desc->flags & (FLAG_FILE_COMPRESSED | FLAG_FILE_LINK))
                ? sizeof(uint32_t)
                : file_desc->file_size;

        uint64_t end = cast(uint64_t, file_entry->file_descriptor_address) + sizeof(file_descriptor_t) +
                file_desc->file_name_len + content_size;

        return ((file_desc->magic == FILE_DESCRIPTOR_MAGIC) and (file_desc->crc32 == crc) and
                (file_desc->file_name_len > 0) and (end <= self->entries_offset));
}

//==============================================================================
/**
 * @brief  Get descriptor of file holding data of link (identical file).
 *
 * @param  self         container instance
 * @param  entry        file entry, replaced by entry of data file
 * @param  desc         file descriptor, replaced by descriptor of data file
 *
 * @return On success (also when the file is not a link) 0 is returned, otherwise -1.
 */
//==============================================================================
static int resolve_link(fpkg_t *self, file_entry_t *entry, file_descriptor_t *desc)
{
        if (not(desc->flags & FLAG_FILE_LINK)) {
                return 0;
        }

        uint32_t content_offset = entry->file_descriptor_address + sizeof(file_descriptor_t) +
                desc->file_name_len;

        uint32_t address;
        if ((desc->flags & FLAG_FILE_COMPRESSED) or
                ((cast(uint64_t, content_offset) + sizeof(uint32_t)) > self->entries_offset) or
                (read_at(self, content_offset, &address, sizeof(address)) != 0)) {
                return -1;
        }

        if (is_encrypted(self)) {
                uint32_t seed = desc->content_prng_seed;
                xcrypt(&address, sizeof(address), &seed);
        }

        file_entry_t data_entry = *entry;
        data_entry.file_descriptor_address = address;

        file_descriptor_t data_desc;

        /* data file: valid descriptor before the link, not a link, the same size */
        if ((address >= entry->file_descriptor_address) or
                (read_file_descriptor(self, &data_entry, &data_desc) != 0) or
                (data_desc.flags & FLAG_FILE_LINK) or (data_desc.file_size != desc->file_size) or
                not is_file_descriptor_valid(self, &data_entry, &data_desc)) {
                return -1;
        }

        *entry = data_entry;
        *desc = data_desc;

        return 0;
}

//==============================================================================
/**
 * @brief  Read (and decode) part of stored content of file.
 *
 * Keystream byte depends only on 8 LSB of LCG state, so seed of position is
 * the content seed advanced by (position mod 256) steps (see fpkg__fseek()).
 *
 * @param  self         container instance
 * @param  file         file
 * @param  pos          position in stored content
 * @param  buf          destination buffer
 * @param  len          number of bytes
 *
 * @return On success 0 is returned, otherwise -1.
 */
//==============================================================================
static int read_content(fpkg_t *self, const fpkg_file_t *file, uint32_t pos, void *buf, uint32_t len)
{
        uint64_t offset = cast(uint64_t, file->content_offset) + pos;

        if (((offset + len) > self->entries_offset) or
                (read_at(self, cast(uint32_t, offset), buf, len) != 0)) {
                return -1;
        }

        if (is_encrypted(self)) {
                uint32_t seed = file->content_prng_seed;

                for (uint32_t n = pos & 0xFF; n > 0; n--) {
                        prng(&seed);
                }

                xcrypt(buf, len, &seed);
        }

        return 0;
}

//==============================================================================
/**
 * @brief  Check block table of compressed file and get size of stored content.
 *
 * @param  self         container instance
 * @param  file         file
 * @param  stored       size of stored content
 *
 * @return On success 0 is returned, otherwise -1.
 */
//==============================================================================
static int compressed_file_size(fpkg_t *self, const fpkg_file_t *file, uint32_t *stored)
{
        if (not self->block_buf) {
                return -1; // compressed file in image without block size
        }

        uint32_t blocks = (file->size >> self->block_shift) +
                ((file->size & ((1UL << self->block_shift) - 1)) ? 1 : 0);

        uint32_t first;

        if ((read_content(self, file, 0, &first, sizeof(first)) != 0) or
                (read_content(self, file, blocks * sizeof(uint32_t), stored, sizeof(*stored)) != 0) or
                (first != ((blocks + 1) * sizeof(uint32_t))) or (*stored < first) or
                ((cast(uint64_t, file->content_offset) + *stored) > self->entries_offset)) {
                return -1;
        }

        return 0;
}

//==============================================================================
/**
 * @brief  Load (decode) block of compressed file to the block buffer.
 *
 * Compressed data is read to the end of the buffer and decoded in place to its
 * beginning (mkfpkg.py stores raw blocks which cannot be decoded so).
 *
 * @param  self         container instance
 * @param  file         file
 * @param  blk          block number
 *
 * @return On success 0 is returned, otherwise -1.
 */
//==============================================================================
static int load_block(fpkg_t *self, const fpkg_file_t *file, uint32_t blk)
{
        if ((self->block_num == blk) and (self->block_file == file->content_offset)) {
                return 0;
        }

        self->block_num = NO_BLOCK;

        uint32_t block_size = 1UL << self->block_shift;
        uint32_t size = min(block_size, file->size - (blk << self->block_shift));

        uint32_t range[2];
        if (read_content(self, file, blk * sizeof(uint32_t), range, sizeof(range)) != 0) {
                return -1;
        }

        uint32_t len = range[1] - range[0];

        if ((range[1] <= range[0]) or (len > size)) {
                return -1;
        }

        if (len == size) {
                if (read_content(self, file, range[0], self->block_buf, size) != 0) {
                        return -1;
                }
        } else {
                uint8_t *src = self->block_buf + block_size + BLOCK_MARGIN(block_size) - len;

                if ((read_content(self, file, range[0], src, len) != 0) or
                        (fastlz2_decompress(src, len, self->block_buf, size) != size)) {
                        return -1;
                }
        }

        self->block_file = file->content_offset;
        self->block_num = blk;
        self->block_len = size;

        return 0;
}

/*==============================================================================
  End of file
==============================================================================*/
