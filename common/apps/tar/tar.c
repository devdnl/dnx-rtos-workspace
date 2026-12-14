/*==============================================================================
File    tar.c

Author  Daniel Zorychta

Brief   tar archiver (ustar format, optional gzip compression).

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

        Archives are created in the POSIX ustar format: names longer than the
        ustar fields (100 + 155 characters) are stored in pax extended headers.
        Reading accepts ustar, GNU (long names) and pax archives, compressed
        archives (gzip) are recognized automatically. Regular files and
        directories are supported; links, devices and FIFOs are skipped.
        Modification time is stored in created archives but not restored at
        extraction (not supported by the file system API).

        Compression uses a reduced deflate window (COMPRESS_WINDOW_BITS,
        COMPRESS_MEM_LEVEL), so it fits small microcontrollers; the stream is
        a standard gzip stream. Decompression needs the full 32 KiB window.

==============================================================================*/

/*==============================================================================
  Include files
==============================================================================*/
#include <dirent.h>
#include <dnx/misc.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <errno.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>
#include <zlib/zlib.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define BLOCK_SIZE     512
#define IO_BUFFER_SIZE 8192
#define ZBUF_SIZE      2048
#define NAME_LEN_MAX   1024
#define PATH_LEN       256
#define PAX_LEN_MAX    4096
#define MAX_DEPTH      32

#define COMPRESS_LEVEL       6
#define COMPRESS_WINDOW_BITS 12 /* 4 KiB window (gzip: +16) */
#define COMPRESS_MEM_LEVEL   4  /* deflate memory ~30 KiB */

#define TYPE_REG          '0'
#define TYPE_AREG         '\0'
#define TYPE_LINK         '1'
#define TYPE_SYMLINK      '2'
#define TYPE_DIR          '5'
#define TYPE_CONT         '7'
#define TYPE_PAX          'x'
#define TYPE_PAX_GLOBAL   'g'
#define TYPE_GNU_LONGNAME 'L'
#define TYPE_GNU_LONGLINK 'K'

#define MODE_MASK      07777
#define OCTAL_SIZE_MAX 077777777777ULL

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
typedef struct {
        char name[100];
        char mode[8];
        char uid[8];
        char gid[8];
        char size[12];
        char mtime[12];
        char chksum[8];
        char typeflag;
        char linkname[100];
        char magic[6];
        char version[2];
        char uname[32];
        char gname[32];
        char devmajor[8];
        char devminor[8];
        char prefix[155];
        char pad[12];
} tar_header_t;

typedef struct {
        FILE *file;
        z_stream zs;
        u8_t *zbuf;
        bool gz;
        bool zinit;
        bool write;
        bool stream_end;
} archive_t;

typedef struct {
        char *path;
        bool has_size;
        u64_t size;
} pax_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/
static bool add_path(const char *path, const char *name, int depth);

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        archive_t ar;
        u8_t *buf;
        FILE *msg;
        const char *archive;
        const char *dir;
        char **members;
        int nmembers;
        char mode;
        bool compress;
        bool verbose;
        bool same_owner;
        bool errors;
        char archive_abs[PATH_LEN];
        char path_abs[PATH_LEN];
        union {
                tar_header_t hdr;
                u8_t block[BLOCK_SIZE];
        };
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(tar, STACK_DEPTH_MEDIUM);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief  Print help message.
 *
 * @param  name         program name
 */
//==============================================================================
static void print_help(const char *name)
{
        printf("Usage: %s -c [-zv] [-f ARCHIVE] [-C DIR] FILE...\n", name);
        printf("       %s -x [-v] [-f ARCHIVE] [-C DIR] [MEMBER...]\n", name);
        printf("       %s -t [-v] [-f ARCHIVE] [MEMBER...]\n", name);
        printf("  -c          create archive\n");
        printf("  -x          extract files\n");
        printf("  -t          list archive content\n");
        printf("  -z          compress archive by gzip (read: detected automatically)\n");
        printf("  -f ARCHIVE  archive file, '-' is stdout/stdin (default)\n");
        printf("  -C DIR      change to directory DIR\n");
        printf("  -o          do not restore owner of files (default for not root)\n");
        printf("  -v          verbose\n");
        printf("Options can be joined without '-' in the first argument (tar czf a.tar.gz dir).\n");
        printf("Links, devices and FIFOs are skipped, modification time is not restored.\n");
}

//==============================================================================
/**
 * @brief  Print error message and mark error.
 *
 * @param  msg          message
 * @param  path         file path (can be NULL)
 * @param  err          errno value (0: no error description)
 *
 * @return Always false.
 */
//==============================================================================
static bool error(const char *msg, const char *path, int err)
{
        global->errors = true;

        if (path and err) {
                fprintf(stderr, "tar: %s: %s: %s\n", path, msg, strerror(err));
        } else if (path) {
                fprintf(stderr, "tar: %s: %s\n", path, msg);
        } else if (err) {
                fprintf(stderr, "tar: %s: %s\n", msg, strerror(err));
        } else {
                fprintf(stderr, "tar: %s\n", msg);
        }

        return false;
}

//==============================================================================
/**
 * @brief  Allocate I/O buffer aligned to data cache line, so block devices can
 *         transfer data directly (DMA) without bounce buffers.
 *
 * @param  size         buffer size
 *
 * @return Pointer to buffer (released by free()) or NULL on error.
 */
//==============================================================================
static void *io_buffer_alloc(size_t size)
{
        long line = sysconf(_SC_LEVEL1_DCACHE_LINESIZE);
        size_t align = (line > (long)sizeof(void *)) ? (size_t)line : sizeof(void *);

        void *buf = NULL;
        return (posix_memalign(&buf, align, size) == 0) ? buf : NULL;
}

//==============================================================================
/**
 * @brief  Create new path: directory + '/' + name.
 *
 * @param  dir          directory (NULL: name only)
 * @param  name         file name
 *
 * @return Allocated path or NULL on error.
 */
//==============================================================================
static char *path_join(const char *dir, const char *name)
{
        if ((dir == NULL) or (name[0] == '/')) {
                return strdup(name);
        }

        size_t dlen = strlen(dir);
        while ((dlen > 1) and (dir[dlen - 1] == '/')) {
                dlen--;
        }

        size_t nlen = strlen(name);
        char *path = malloc(dlen + nlen + 2);
        if (path) {
                memcpy(path, dir, dlen);
                size_t n = dlen;
                if ((n == 0) or (path[n - 1] != '/')) {
                        path[n++] = '/';
                }
                memcpy(path + n, name, nlen + 1);
        }

        return path;
}

//==============================================================================
/**
 * @brief  Create absolute path without '.' and '..' components.
 *
 * @param  path         path
 * @param  buf          result buffer
 * @param  size         buffer size
 *
 * @return true on success.
 */
//==============================================================================
static bool abs_path(const char *path, char *buf, size_t size)
{
        char *tmp = malloc(size);
        if (tmp == NULL) {
                return false;
        }

        tmp[0] = '\0';

        if (path[0] != '/') {
                if (getcwd(tmp, size) == NULL) {
                        free(tmp);
                        return false;
                }
                strlcat(tmp, "/", size);
        }

        bool ok = strlcat(tmp, path, size) < size;

        size_t n = 0;
        buf[n++] = '/';

        const char *p = tmp;
        while (ok and *p) {
                while (*p == '/') {
                        p++;
                }

                const char *seg = p;
                while (*p and (*p != '/')) {
                        p++;
                }

                size_t len = p - seg;

                if ((len == 0) or ((len == 1) and (seg[0] == '.'))) {
                        continue;

                } else if ((len == 2) and (seg[0] == '.') and (seg[1] == '.')) {
                        while ((n > 1) and (buf[n - 1] != '/')) {
                                n--;
                        }
                        if (n > 1) {
                                n--;
                        }

                } else {
                        if ((n + len + 2) > size) {
                                ok = false;
                                break;
                        }
                        if (buf[n - 1] != '/') {
                                buf[n++] = '/';
                        }
                        memcpy(&buf[n], seg, len);
                        n += len;
                }
        }

        buf[n] = '\0';

        free(tmp);

        return ok;
}

//==============================================================================
/**
 * @brief  Open archive file.
 *
 * @param  write        open for writing
 *
 * @return true on success.
 */
//==============================================================================
static bool archive_open(bool write)
{
        archive_t *ar = &global->ar;

        memset(ar, 0, sizeof(*ar));
        ar->write = write;

        if (isstreq(global->archive, "-")) {
                ar->file = write ? stdout : stdin;
        } else {
                ar->file = fopen(global->archive, write ? "w" : "r");
                if (ar->file == NULL) {
                        return error("cannot open", global->archive, errno);
                }
        }

        ar->zbuf = malloc(ZBUF_SIZE);
        if (ar->zbuf == NULL) {
                return error("cannot open", global->archive, ENOMEM);
        }

        if (write) {
                if (global->compress) {
                        int err = deflateInit2(&ar->zs, COMPRESS_LEVEL, Z_DEFLATED, 16 + COMPRESS_WINDOW_BITS,
                                COMPRESS_MEM_LEVEL, Z_DEFAULT_STRATEGY);
                        if (err != Z_OK) {
                                return error("compression", NULL, ENOMEM);
                        }

                        ar->gz = true;
                        ar->zinit = true;
                        ar->zs.next_out = ar->zbuf;
                        ar->zs.avail_out = ZBUF_SIZE;
                }

        } else {
                // gzip stream is recognized by the magic number
                size_t n = fread(ar->zbuf, 1, ZBUF_SIZE, ar->file);
                ar->zs.next_in = ar->zbuf;
                ar->zs.avail_in = n;

                if ((n >= 2) and (ar->zbuf[0] == 0x1F) and (ar->zbuf[1] == 0x8B)) {
                        if (inflateInit2(&ar->zs, 16 + MAX_WBITS) != Z_OK) {
                                return error("decompression", NULL, ENOMEM);
                        }

                        ar->gz = true;
                        ar->zinit = true;
                }
        }

        return true;
}

//==============================================================================
/**
 * @brief  Write compressed data of the deflate output buffer.
 *
 * @return true on success.
 */
//==============================================================================
static bool archive_flush_zbuf(void)
{
        archive_t *ar = &global->ar;

        size_t n = ZBUF_SIZE - ar->zs.avail_out;
        if (n and (fwrite(ar->zbuf, 1, n, ar->file) != n)) {
                return error("write error", global->archive, errno);
        }

        ar->zs.next_out = ar->zbuf;
        ar->zs.avail_out = ZBUF_SIZE;

        return true;
}

//==============================================================================
/**
 * @brief  Write data to archive.
 *
 * @param  data         data
 * @param  len          data length
 *
 * @return true on success.
 */
//==============================================================================
static bool archive_write(const void *data, size_t len)
{
        archive_t *ar = &global->ar;

        if (not ar->gz) {
                if (fwrite(data, 1, len, ar->file) != len) {
                        return error("write error", global->archive, errno);
                }
                return true;
        }

        ar->zs.next_in = (Bytef *)data;
        ar->zs.avail_in = len;

        while (ar->zs.avail_in) {
                if (deflate(&ar->zs, Z_NO_FLUSH) == Z_STREAM_ERROR) {
                        return error("compression error", NULL, 0);
                }

                if ((ar->zs.avail_out == 0) and not archive_flush_zbuf()) {
                        return false;
                }
        }

        return true;
}

//==============================================================================
/**
 * @brief  Read data from archive.
 *
 * @param  data         buffer
 * @param  len          number of bytes to read
 *
 * @return Number of bytes read (less than len: end of archive or error).
 */
//==============================================================================
static size_t archive_read(void *data, size_t len)
{
        archive_t *ar = &global->ar;
        u8_t *dst = data;
        size_t done = 0;

        if (not ar->gz) {
                // data read at open
                size_t n = min(len, (size_t)ar->zs.avail_in);
                if (n) {
                        memcpy(dst, ar->zs.next_in, n);
                        ar->zs.next_in += n;
                        ar->zs.avail_in -= n;
                        done = n;
                }

                // unbuffered stream (pipe) returns available data only
                while (done < len) {
                        size_t r = fread(dst + done, 1, len - done, ar->file);
                        if (r == 0) {
                                if (ferror(ar->file)) {
                                        error("read error", global->archive, errno);
                                }
                                break;
                        }
                        done += r;
                }

                return done;
        }

        ar->zs.next_out = dst;
        ar->zs.avail_out = len;

        while (ar->zs.avail_out and not ar->stream_end) {
                if (ar->zs.avail_in == 0) {
                        ar->zs.next_in = ar->zbuf;
                        ar->zs.avail_in = fread(ar->zbuf, 1, ZBUF_SIZE, ar->file);

                        if (ar->zs.avail_in == 0) {
                                if (ferror(ar->file)) {
                                        error("read error", global->archive, errno);
                                } else {
                                        error("unexpected end of compressed data", global->archive, 0);
                                }
                                break;
                        }
                }

                int err = inflate(&ar->zs, Z_NO_FLUSH);

                if (err == Z_STREAM_END) {
                        // next member of gzip file
                        if (ar->zs.avail_in == 0) {
                                ar->zs.next_in = ar->zbuf;
                                ar->zs.avail_in = fread(ar->zbuf, 1, ZBUF_SIZE, ar->file);
                        }

                        if ((ar->zs.avail_in >= 2) and (ar->zs.next_in[0] == 0x1F) and
                                (ar->zs.next_in[1] == 0x8B)) {
                                inflateReset(&ar->zs);
                        } else {
                                ar->stream_end = true;
                        }

                } else if ((err != Z_OK) and (err != Z_BUF_ERROR)) {
                        error(ar->zs.msg ? ar->zs.msg : "decompression error", global->archive, 0);
                        break;
                }
        }

        return len - ar->zs.avail_out;
}

//==============================================================================
/**
 * @brief  Close archive.
 *
 * @return true on success.
 */
//==============================================================================
static bool archive_close(void)
{
        archive_t *ar = &global->ar;
        bool ok = true;

        if (ar->zinit) {
                if (ar->write) {
                        int err = Z_OK;
                        ar->zs.avail_in = 0;
                        do {
                                err = deflate(&ar->zs, Z_FINISH);
                                if (err == Z_STREAM_ERROR) {
                                        ok = error("compression error", NULL, 0);
                                        break;
                                }
                                ok = archive_flush_zbuf();
                        } while (ok and (err != Z_STREAM_END));

                        deflateEnd(&ar->zs);
                } else {
                        inflateEnd(&ar->zs);
                }
        }

        if (ar->file) {
                if (ar->write and (fflush(ar->file) != 0)) {
                        ok = error("write error", global->archive, errno);
                }

                if ((ar->file != stdout) and (ar->file != stdin)) {
                        if (fclose(ar->file) != 0) {
                                ok = error("write error", global->archive, errno);
                        }
                }
        }

        free(ar->zbuf);
        memset(ar, 0, sizeof(*ar));

        return ok;
}

//==============================================================================
/**
 * @brief  Write octal number to header field (terminated by NUL).
 *
 * @param  field        field
 * @param  size         field size
 * @param  val          value
 */
//==============================================================================
static void put_octal(char *field, size_t size, u64_t val)
{
        field[size - 1] = '\0';

        for (size_t i = size - 1; i > 0; i--) {
                field[i - 1] = '0' + (val & 7);
                val >>= 3;
        }
}

//==============================================================================
/**
 * @brief  Read number of header field (octal or GNU base-256).
 *
 * @param  field        field
 * @param  size         field size
 *
 * @return Value.
 */
//==============================================================================
static u64_t get_number(const char *field, size_t size)
{
        const u8_t *f = (const u8_t *)field;
        u64_t val = 0;

        if (f[0] & 0x80) {
                val = f[0] & 0x3F;
                for (size_t i = 1; i < size; i++) {
                        val = (val << 8) | f[i];
                }
                return val;
        }

        size_t i = 0;
        while ((i < size) and (f[i] == ' ')) {
                i++;
        }

        while ((i < size) and (f[i] >= '0') and (f[i] <= '7')) {
                val = (val << 3) | (f[i] - '0');
                i++;
        }

        return val;
}

//==============================================================================
/**
 * @brief  Copy string to header field (not terminated if field is full).
 *
 * @param  field        field
 * @param  size         field size
 * @param  str          string
 * @param  len          string length
 */
//==============================================================================
static void put_string(char *field, size_t size, const char *str, size_t len)
{
        memcpy(field, str, min(len, size));
}

//==============================================================================
/**
 * @brief  Calculate checksum of header in global->hdr.
 *
 * @param  sign         bytes are signed (old archivers)
 *
 * @return Checksum.
 */
//==============================================================================
static u32_t header_checksum(bool sign)
{
        u32_t sum = 0;

        for (size_t i = 0; i < BLOCK_SIZE; i++) {
                if ((i >= offsetof(tar_header_t, chksum)) and (i < offsetof(tar_header_t, typeflag))) {
                        sum += ' ';
                } else if (sign) {
                        sum += (u32_t)(i32_t)(int8_t)global->block[i];
                } else {
                        sum += global->block[i];
                }
        }

        return sum;
}

//==============================================================================
/**
 * @brief  Write zero padding of data to block size.
 *
 * @param  size         data size
 *
 * @return true on success.
 */
//==============================================================================
static bool write_padding(u64_t size)
{
        size_t pad = (BLOCK_SIZE - (size % BLOCK_SIZE)) % BLOCK_SIZE;

        if (pad) {
                memset(global->buf, 0, pad);
                return archive_write(global->buf, pad);
        }

        return true;
}

//==============================================================================
/**
 * @brief  Write header of global->hdr (fields except checksum and magic are
 *         already set).
 *
 * @return true on success.
 */
//==============================================================================
static bool write_header(void)
{
        memcpy(global->hdr.magic, "ustar", 6);
        memcpy(global->hdr.version, "00", 2);
        put_octal(global->hdr.chksum, 7, header_checksum(false));
        global->hdr.chksum[7] = ' ';

        return archive_write(global->block, BLOCK_SIZE);
}

//==============================================================================
/**
 * @brief  Write pax extended header with path of the next entry.
 *
 * @param  name         path stored in archive
 * @param  st           file status
 *
 * @return true on success.
 */
//==============================================================================
static bool write_pax_path(const char *name, const struct stat *st)
{
        // record "<len> path=<name>\n", length includes its own digits
        size_t len = strlen(name);
        size_t rec = len + 7; // " path=" + "\n"
        size_t digits = 1;
        while (true) {
                size_t total = rec + digits;
                size_t d = 1;
                for (size_t v = total; v >= 10; v /= 10) {
                        d++;
                }
                if (d == digits) {
                        rec = total;
                        break;
                }
                digits = d;
        }

        char *data = malloc(rec + 1);
        if (data == NULL) {
                return error("cannot store name", name, ENOMEM);
        }

        snprintf(data, rec + 1, "%u path=%s\n", (unsigned)rec, name);

        memset(global->block, 0, BLOCK_SIZE);

        // name of header: PaxHeader/<base name>
        const char *base = strrchr(name, '/');
        base = (base and base[1]) ? base + 1 : name;
        char hname[100];
        int hlen = snprintf(hname, sizeof(hname), "PaxHeader/%s", base);
        put_string(global->hdr.name, sizeof(global->hdr.name), hname, min((size_t)hlen, sizeof(hname) - 1));

        put_octal(global->hdr.mode, sizeof(global->hdr.mode), st->st_mode & 0644);
        put_octal(global->hdr.uid, sizeof(global->hdr.uid), st->st_uid);
        put_octal(global->hdr.gid, sizeof(global->hdr.gid), st->st_gid);
        put_octal(global->hdr.size, sizeof(global->hdr.size), rec);
        put_octal(global->hdr.mtime, sizeof(global->hdr.mtime), st->st_mtime > 0 ? (u64_t)st->st_mtime : 0);
        global->hdr.typeflag = TYPE_PAX;

        bool ok = write_header() and archive_write(data, rec) and write_padding(rec);

        free(data);

        return ok;
}

//==============================================================================
/**
 * @brief  Write header of archive entry.
 *
 * @param  name         path stored in archive (directory with '/' at the end)
 * @param  st           file status
 * @param  type         entry type
 * @param  size         data size
 *
 * @return true on success.
 */
//==============================================================================
static bool write_entry_header(const char *name, const struct stat *st, char type, u64_t size)
{
        size_t len = strlen(name);
        size_t split = 0;
        bool pax = false;

        if (len > sizeof(global->hdr.name)) {
                // ustar: prefix + '/' + name
                pax = true;
                for (size_t i = len; i > 0; i--) {
                        if ((name[i - 1] == '/') and (i - 1 > 0) and (i - 1 <= sizeof(global->hdr.prefix)) and
                                ((len - i) <= sizeof(global->hdr.name)) and (len - i > 0)) {
                                split = i;
                                pax = false;
                                break;
                        }
                }
        }

        if (pax and not write_pax_path(name, st)) {
                return false;
        }

        memset(global->block, 0, BLOCK_SIZE);

        if (pax) {
                put_string(global->hdr.name, sizeof(global->hdr.name), name, sizeof(global->hdr.name));
        } else if (split) {
                put_string(global->hdr.prefix, sizeof(global->hdr.prefix), name, split - 1);
                put_string(global->hdr.name, sizeof(global->hdr.name), name + split, len - split);
        } else {
                put_string(global->hdr.name, sizeof(global->hdr.name), name, len);
        }

        put_octal(global->hdr.mode, sizeof(global->hdr.mode), st->st_mode & MODE_MASK);
        put_octal(global->hdr.uid, sizeof(global->hdr.uid), st->st_uid);
        put_octal(global->hdr.gid, sizeof(global->hdr.gid), st->st_gid);
        put_octal(global->hdr.size, sizeof(global->hdr.size), size);
        put_octal(global->hdr.mtime, sizeof(global->hdr.mtime), st->st_mtime > 0 ? (u64_t)st->st_mtime : 0);
        put_octal(global->hdr.devmajor, sizeof(global->hdr.devmajor), 0);
        put_octal(global->hdr.devminor, sizeof(global->hdr.devminor), 0);
        global->hdr.typeflag = type;

        return write_header();
}

//==============================================================================
/**
 * @brief  Add regular file to archive.
 *
 * @param  path         file path
 * @param  name         path stored in archive
 * @param  st           file status
 *
 * @return true on success, false on archive write error (file errors are
 *         reported and the file is skipped).
 */
//==============================================================================
static bool add_file(const char *path, const char *name, const struct stat *st)
{
        if (st->st_size > OCTAL_SIZE_MAX) {
                error("file too large", path, 0);
                return true;
        }

        FILE *f = fopen(path, "r");
        if (f == NULL) {
                error("cannot open", path, errno);
                return true;
        }

        if (not write_entry_header(name, st, TYPE_REG, st->st_size)) {
                fclose(f);
                return false;
        }

        // archive is already damaged when a part of data is missing: data are padded by zeros
        u64_t left = st->st_size;
        bool ok = true;
        bool read_ok = true;

        while (ok and left) {
                size_t chunk = (size_t)min(left, (u64_t)IO_BUFFER_SIZE);
                size_t n = read_ok ? fread(global->buf, 1, chunk, f) : 0;

                if ((n < chunk) and read_ok) {
                        read_ok = false;
                        if (ferror(f)) {
                                error("read error", path, errno);
                        } else {
                                error("file shrank, padded with zeros", path, 0);
                        }
                }

                memset(global->buf + n, 0, chunk - n);
                ok = archive_write(global->buf, chunk);
                left -= chunk;
        }

        fclose(f);

        return ok and write_padding(st->st_size);
}

//==============================================================================
/**
 * @brief  Compare names (qsort).
 */
//==============================================================================
static int compare_names(const void *a, const void *b)
{
        return strcmp(*(char *const *)a, *(char *const *)b);
}

//==============================================================================
/**
 * @brief  Read sorted directory entry names.
 *
 * @param  path         directory path
 *
 * @return NULL terminated array of names or NULL on error.
 */
//==============================================================================
static char **read_names(const char *path)
{
        DIR *dir = opendir(path);
        if (dir == NULL) {
                return NULL;
        }

        size_t cap = 8;
        size_t cnt = 0;
        char **names = calloc(cap + 1, sizeof(char *));

        dirent_t *dirent = NULL;
        while (names and (dirent = readdir(dir))) {
                if (isstreq(dirent->d_name, ".") or isstreq(dirent->d_name, "..")) {
                        continue;
                }

                if (cnt == cap) {
                        char **n = realloc(names, (cap * 2 + 1) * sizeof(char *));
                        if (n == NULL) {
                                break;
                        }
                        names = n;
                        cap *= 2;
                }

                names[cnt] = strdup(dirent->d_name);
                if (names[cnt] == NULL) {
                        break;
                }
                names[++cnt] = NULL;
        }

        closedir(dir);

        // not complete list is an error
        if (names and dirent) {
                for (size_t i = 0; i < cnt; i++) {
                        free(names[i]);
                }
                free(names);
                names = NULL;
        }

        if (names == NULL) {
                errno = ENOMEM;
        } else {
                qsort(names, cnt, sizeof(char *), compare_names);
        }

        return names;
}

//==============================================================================
/**
 * @brief  Add directory and its content to archive.
 *
 * @param  path         directory path
 * @param  name         path stored in archive
 * @param  st           directory status
 * @param  depth        recursion depth
 *
 * @return true on success (errors of content are reported and skipped).
 */
//==============================================================================
static bool add_dir(const char *path, const char *name, const struct stat *st, int depth)
{
        // directory name with '/' at the end ("." when archive root is the directory itself)
        char *dname = NULL;
        size_t len = strlen(name);
        if (len == 0) {
                dname = strdup("./");
        } else {
                dname = malloc(len + 2);
                if (dname) {
                        memcpy(dname, name, len);
                        dname[len] = '/';
                        dname[len + 1] = '\0';
                }
        }

        if (dname == NULL) {
                return error("cannot add", path, ENOMEM);
        }

        bool ok = write_entry_header(dname, st, TYPE_DIR, 0);
        free(dname);

        if (not ok) {
                return false;
        }

        if (depth >= MAX_DEPTH) {
                error("directory nesting too deep", path, 0);
                return true;
        }

        char **names = read_names(path);
        if (names == NULL) {
                error("cannot read directory", path, errno);
                return true;
        }

        for (size_t i = 0; ok and names[i]; i++) {
                char *sub = path_join(path, names[i]);
                char *subname = (len == 0) ? strdup(names[i]) : path_join(name, names[i]);

                if (sub and subname) {
                        ok = add_path(sub, subname, depth + 1);
                } else {
                        ok = error("cannot add", names[i], ENOMEM);
                }

                free(sub);
                free(subname);
        }

        for (size_t i = 0; names[i]; i++) {
                free(names[i]);
        }
        free(names);

        return ok;
}

//==============================================================================
/**
 * @brief  Add file or directory to archive.
 *
 * @param  path         file path
 * @param  name         path stored in archive
 * @param  depth        recursion depth
 *
 * @return true on success, false on archive write error (other errors are
 *         reported and the file is skipped).
 */
//==============================================================================
static bool add_path(const char *path, const char *name, int depth)
{
        struct stat st;
        if (stat(path, &st) != 0) {
                error("cannot stat", path, errno);
                return true;
        }

        // archive is not stored in itself
        if (global->archive_abs[0] and abs_path(path, global->path_abs, sizeof(global->path_abs)) and
                isstreq(global->path_abs, global->archive_abs)) {
                fprintf(stderr, "tar: %s: file is the archive; not dumped\n", path);
                return true;
        }

        if (S_ISDIR(st.st_mode)) {
                if (global->verbose) {
                        fprintf(global->msg, "%s/\n", *name ? name : ".");
                }
                return add_dir(path, name, &st, depth);

        } else if (S_ISREG(st.st_mode)) {
                if (global->verbose) {
                        fprintf(global->msg, "%s\n", name);
                }
                return add_file(path, name, &st);

        } else {
                fprintf(stderr, "tar: %s: special file not archived\n", path);
                return true;
        }
}

//==============================================================================
/**
 * @brief  Archive name of the file given in command line: leading '/', './'
 *         and trailing '/' are removed.
 *
 * @param  path         path given by user
 *
 * @return Pointer to allocated name.
 */
//==============================================================================
static char *member_name(const char *path)
{
        bool stripped = false;

        while (true) {
                if (path[0] == '/') {
                        path++;
                        stripped = true;
                } else if ((path[0] == '.') and (path[1] == '/')) {
                        path += 2;
                } else {
                        break;
                }
        }

        if (stripped) {
                fprintf(stderr, "tar: Removing leading '/' from member names\n");
        }

        if (isstreq(path, ".")) {
                path = "";
        }

        char *name = strdup(path);
        if (name) {
                size_t len = strlen(name);
                while ((len > 0) and (name[len - 1] == '/')) {
                        name[--len] = '\0';
                }
        }

        return name;
}

//==============================================================================
/**
 * @brief  Create archive.
 *
 * @return true on success.
 */
//==============================================================================
static bool create(void)
{
        if (global->nmembers == 0) {
                fprintf(stderr, "tar: Cowardly refusing to create an empty archive\n");
                return false;
        }

        if (not isstreq(global->archive, "-")) {
                if (not abs_path(global->archive, global->archive_abs, sizeof(global->archive_abs))) {
                        global->archive_abs[0] = '\0';
                }
        }

        if (not archive_open(true)) {
                archive_close();
                return false;
        }

        bool ok = true;

        for (int i = 0; ok and (i < global->nmembers); i++) {
                char *path = path_join(global->dir, global->members[i]);
                char *name = member_name(global->members[i]);

                if (path and name) {
                        ok = add_path(path, name, 0);
                } else {
                        ok = error("cannot add", global->members[i], ENOMEM);
                }

                free(path);
                free(name);
        }

        // end of archive: two zero blocks
        if (ok) {
                memset(global->buf, 0, 2 * BLOCK_SIZE);
                ok = archive_write(global->buf, 2 * BLOCK_SIZE);
        }

        return archive_close() and ok;
}

//==============================================================================
/**
 * @brief  Skip data of archive entry.
 *
 * @param  size         data size (without padding)
 *
 * @return true on success.
 */
//==============================================================================
static bool skip_data(u64_t size)
{
        u64_t left = ((size + BLOCK_SIZE - 1) / BLOCK_SIZE) * BLOCK_SIZE;

        while (left) {
                size_t chunk = (size_t)min(left, (u64_t)IO_BUFFER_SIZE);
                if (archive_read(global->buf, chunk) != chunk) {
                        return error("unexpected end of archive", global->archive, 0);
                }
                left -= chunk;
        }

        return true;
}

//==============================================================================
/**
 * @brief  Read data of archive entry (pax header, GNU long name) to string.
 *
 * @param  size         data size
 *
 * @return Allocated string or NULL on error (data are skipped).
 */
//==============================================================================
static char *read_data_string(u64_t size)
{
        if (size > PAX_LEN_MAX) {
                error("extended header too long, skipped", NULL, 0);
                skip_data(size);
                return NULL;
        }

        size_t padded = ((size_t)size + BLOCK_SIZE - 1) & ~(size_t)(BLOCK_SIZE - 1);
        char *str = malloc(padded + 1);
        if (str == NULL) {
                error("extended header", NULL, ENOMEM);
                skip_data(size);
                return NULL;
        }

        if (archive_read(str, padded) != padded) {
                error("unexpected end of archive", global->archive, 0);
                free(str);
                return NULL;
        }

        str[size] = '\0';

        return str;
}

//==============================================================================
/**
 * @brief  Parse pax extended header (path and size records are used).
 *
 * @param  data         records
 * @param  size         records size
 * @param  pax          result
 */
//==============================================================================
static void parse_pax(char *data, size_t size, pax_t *pax)
{
        size_t pos = 0;

        while (pos < size) {
                char *rec = data + pos;
                char *end = NULL;
                unsigned long len = strtoul(rec, &end, 10);

                if ((len == 0) or (end == rec) or (*end != ' ') or (len > size - pos) or
                        (rec[len - 1] != '\n')) {
                        error("invalid extended header", NULL, 0);
                        return;
                }

                rec[len - 1] = '\0';
                char *key = end + 1;
                char *val = strchr(key, '=');

                if (val) {
                        *val++ = '\0';

                        if (isstreq(key, "path")) {
                                free(pax->path);
                                pax->path = strdup(val);

                        } else if (isstreq(key, "size")) {
                                u64_t v = 0;
                                for (const char *p = val; (*p >= '0') and (*p <= '9'); p++) {
                                        v = v * 10 + (*p - '0');
                                }
                                pax->size = v;
                                pax->has_size = true;
                        }
                }

                pos += len;
        }
}

//==============================================================================
/**
 * @brief  Check if entry is selected by members given in command line.
 *
 * @param  name         entry name
 *
 * @return true if selected.
 */
//==============================================================================
static bool selected(const char *name)
{
        if (global->nmembers == 0) {
                return true;
        }

        while ((name[0] == '.') and (name[1] == '/')) {
                name += 2;
        }

        for (int i = 0; i < global->nmembers; i++) {
                const char *m = global->members[i];
                while ((m[0] == '.') and (m[1] == '/')) {
                        m += 2;
                }

                size_t len = strlen(m);
                while ((len > 0) and (m[len - 1] == '/')) {
                        len--;
                }

                if ((strncmp(name, m, len) == 0) and ((name[len] == '\0') or (name[len] == '/'))) {
                        return true;
                }
        }

        return false;
}

//==============================================================================
/**
 * @brief  Make safe relative path of entry: leading '/' are removed, entries
 *         with '..' component are rejected.
 *
 * @param  name         entry name
 *
 * @return Relative path (part of name) or NULL if not safe.
 */
//==============================================================================
static const char *safe_name(const char *name)
{
        while (name[0] == '/') {
                name++;
        }

        for (const char *p = name; *p;) {
                const char *seg = p;
                while (*p and (*p != '/')) {
                        p++;
                }
                if (((p - seg) == 2) and (seg[0] == '.') and (seg[1] == '.')) {
                        return NULL;
                }
                while (*p == '/') {
                        p++;
                }
        }

        return name;
}

//==============================================================================
/**
 * @brief  Create directory and its parents.
 *
 * @param  path         directory path
 * @param  mode         mode of created directory
 * @param  last         create also the last component
 *
 * @return true on success.
 */
//==============================================================================
static bool make_dirs(char *path, mode_t mode, bool last)
{
        size_t len = strlen(path);
        while ((len > 1) and (path[len - 1] == '/')) {
                path[--len] = '\0';
        }

        for (size_t i = 1; i <= len; i++) {
                if ((path[i] != '/') and (path[i] != '\0')) {
                        continue;
                }

                if ((path[i] == '\0') and not last) {
                        break;
                }

                if (path[i - 1] == '/') {
                        continue;
                }

                char c = path[i];
                path[i] = '\0';

                struct stat st;
                bool ok = true;
                if (stat(path, &st) == 0) {
                        if (not S_ISDIR(st.st_mode)) {
                                errno = ENOTDIR;
                                ok = false;
                        }
                } else if (mkdir(path, (c == '\0') ? mode : 0777) != 0) {
                        ok = false;
                }

                path[i] = c;

                if (not ok) {
                        return false;
                }
        }

        return true;
}

//==============================================================================
/**
 * @brief  Restore mode and owner of extracted file. Errors are ignored (file
 *         systems which do not support them).
 *
 * @param  path         file path
 */
//==============================================================================
static void restore_attributes(const char *path)
{
        mode_t mode = get_number(global->hdr.mode, sizeof(global->hdr.mode)) & MODE_MASK;
        uid_t uid = get_number(global->hdr.uid, sizeof(global->hdr.uid));
        gid_t gid = get_number(global->hdr.gid, sizeof(global->hdr.gid));

        if (global->same_owner) {
                chown(path, uid, gid);
        }

        chmod(path, mode);
}

//==============================================================================
/**
 * @brief  Extract regular file.
 *
 * @param  path         destination path
 * @param  size         data size
 *
 * @return true on success, false on archive read error.
 */
//==============================================================================
static bool extract_file(char *path, u64_t size)
{
        bool skip = false;

        struct stat st;
        if ((stat(path, &st) == 0) and S_ISDIR(st.st_mode)) {
                error("cannot overwrite directory", path, 0);
                skip = true;
        } else if (not make_dirs(path, 0777, false)) {
                error("cannot create directory", path, errno);
                skip = true;
        }

        FILE *f = NULL;
        if (not skip) {
                f = fopen(path, "w");
                if (f == NULL) {
                        error("cannot create", path, errno);
                }
        }

        u64_t left = ((size + BLOCK_SIZE - 1) / BLOCK_SIZE) * BLOCK_SIZE;
        u64_t data = size;
        bool write_ok = (f != NULL);

        while (left) {
                size_t chunk = (size_t)min(left, (u64_t)IO_BUFFER_SIZE);
                if (archive_read(global->buf, chunk) != chunk) {
                        if (f) {
                                fclose(f);
                        }
                        return error("unexpected end of archive", global->archive, 0);
                }

                size_t n = (size_t)min(data, (u64_t)chunk);
                if (write_ok and n and (fwrite(global->buf, 1, n, f) != n)) {
                        error("write error", path, errno);
                        write_ok = false;
                }

                data -= n;
                left -= chunk;
        }

        if (f) {
                if (fclose(f) != 0) {
                        if (write_ok) {
                                error("write error", path, errno);
                        }
                } else if (write_ok) {
                        restore_attributes(path);
                }
        }

        return true;
}

//==============================================================================
/**
 * @brief  Print entry of list (option -t).
 *
 * @param  name         entry name
 * @param  size         data size
 */
//==============================================================================
static void print_entry(const char *name, u64_t size)
{
        if (not global->verbose) {
                printf("%s\n", name);
                return;
        }

        char type = global->hdr.typeflag;
        mode_t mode = get_number(global->hdr.mode, sizeof(global->hdr.mode));
        char perm[11];
        perm[0] = (type == TYPE_DIR) ? 'd' : (type == TYPE_SYMLINK) ? 'l' : (type == TYPE_LINK) ? 'h' : '-';
        const char *rwx = "rwxrwxrwx";
        for (int i = 0; i < 9; i++) {
                perm[i + 1] = (mode & (0400 >> i)) ? rwx[i] : '-';
        }
        perm[10] = '\0';

        time_t mtime = get_number(global->hdr.mtime, sizeof(global->hdr.mtime));
        struct tm tm;
        char date[20] = "";
        if (gmtime_r(&mtime, &tm)) {
                strftime(date, sizeof(date), "%Y-%m-%d %H:%M", &tm);
        }

        printf("%s %u/%u %9llu %s %s\n", perm, (unsigned)get_number(global->hdr.uid, sizeof(global->hdr.uid)),
                (unsigned)get_number(global->hdr.gid, sizeof(global->hdr.gid)), (unsigned long long)size,
                date, name);
}

//==============================================================================
/**
 * @brief  Extract or list archive.
 *
 * @param  extract      extract files (false: list)
 *
 * @return true on success.
 */
//==============================================================================
static bool extract(bool extract)
{
        if (not archive_open(false)) {
                archive_close();
                return false;
        }

        pax_t pax = {.path = NULL, .has_size = false, .size = 0};
        char *long_name = NULL;
        int zero_blocks = 0;
        bool ok = true;

        while (ok) {
                size_t n = archive_read(global->block, BLOCK_SIZE);
                if (n == 0) {
                        // end of file without end-of-archive blocks is accepted
                        break;
                } else if (n != BLOCK_SIZE) {
                        ok = error("unexpected end of archive", global->archive, 0);
                        break;
                }

                bool zero = true;
                for (size_t i = 0; zero and (i < BLOCK_SIZE); i++) {
                        zero = (global->block[i] == 0);
                }

                if (zero) {
                        if (++zero_blocks == 2) {
                                break;
                        }
                        continue;
                }
                zero_blocks = 0;

                u32_t sum = get_number(global->hdr.chksum, sizeof(global->hdr.chksum));
                if ((sum != header_checksum(false)) and (sum != header_checksum(true))) {
                        ok = error("invalid header (checksum)", global->archive, 0);
                        break;
                }

                char type = global->hdr.typeflag;
                u64_t size = get_number(global->hdr.size, sizeof(global->hdr.size));

                if ((type == TYPE_PAX) or (type == TYPE_GNU_LONGNAME)) {
                        char *data = read_data_string(size);
                        if (data and (type == TYPE_PAX)) {
                                parse_pax(data, size, &pax);
                                free(data);
                        } else if (data) {
                                free(long_name);
                                long_name = data;
                        }
                        continue;

                } else if ((type == TYPE_PAX_GLOBAL) or (type == TYPE_GNU_LONGLINK)) {
                        ok = skip_data(size);
                        continue;
                }

                if (pax.has_size) {
                        size = pax.size;
                }

                // entry name: pax path, GNU long name or ustar prefix and name
                char *name = NULL;
                if (pax.path) {
                        name = pax.path;
                        pax.path = NULL;
                } else if (long_name) {
                        name = long_name;
                        long_name = NULL;
                } else {
                        name = malloc(sizeof(global->hdr.prefix) + sizeof(global->hdr.name) + 2);
                        if (name) {
                                size_t plen = strnlen(global->hdr.prefix, sizeof(global->hdr.prefix));
                                size_t nlen = strnlen(global->hdr.name, sizeof(global->hdr.name));
                                bool ustar = (memcmp(global->hdr.magic, "ustar", 5) == 0);
                                size_t pos = 0;
                                if (ustar and plen) {
                                        memcpy(name, global->hdr.prefix, plen);
                                        name[plen] = '/';
                                        pos = plen + 1;
                                }
                                memcpy(name + pos, global->hdr.name, nlen);
                                name[pos + nlen] = '\0';
                        }
                }

                pax.has_size = false;

                if (name == NULL) {
                        ok = error("cannot read entry", NULL, ENOMEM) and skip_data(size);
                        continue;
                }

                // directories do not have data
                if (type == TYPE_DIR) {
                        size = 0;
                }

                if (not selected(name)) {
                        ok = skip_data(size);

                } else if (not extract) {
                        print_entry(name, size);
                        ok = skip_data(size);

                } else {
                        const char *rel = safe_name(name);

                        if (rel == NULL) {
                                error("path contains '..', skipped", name, 0);
                                ok = skip_data(size);

                        } else if (*rel == '\0') {
                                ok = skip_data(size);

                        } else {
                                char *path = path_join(global->dir, rel);

                                if (global->verbose) {
                                        fprintf(global->msg, "%s\n", name);
                                }

                                if (path == NULL) {
                                        error("cannot extract", name, ENOMEM);
                                        ok = skip_data(size);

                                } else if (type == TYPE_DIR) {
                                        mode_t mode = get_number(global->hdr.mode, sizeof(global->hdr.mode));
                                        if (make_dirs(path, (mode & MODE_MASK) | 0700, true)) {
                                                restore_attributes(path);
                                        } else {
                                                error("cannot create directory", path, errno);
                                        }

                                } else if ((type == TYPE_REG) or (type == TYPE_AREG) or (type == TYPE_CONT)) {
                                        ok = extract_file(path, size);

                                } else {
                                        fprintf(stderr,
                                                "tar: %s: links and special files not supported, skipped\n",
                                                name);
                                        ok = skip_data(size);
                                }

                                free(path);
                        }
                }

                free(name);
        }

        free(pax.path);
        free(long_name);

        return archive_close() and ok;
}

//==============================================================================
/**
 * @brief  Set operation mode.
 *
 * @param  mode         operation (c, x, t)
 *
 * @return true on success.
 */
//==============================================================================
static bool set_mode(char mode)
{
        if (global->mode and (global->mode != mode)) {
                fprintf(stderr, "tar: You may not specify more than one of -c, -x, -t\n");
                return false;
        }

        global->mode = mode;
        return true;
}

//==============================================================================
/**
 * @brief  Parse options of one argument.
 *
 * @param  opts         option characters
 * @param  argc         argument count
 * @param  argv         arguments
 * @param  next         index of next argument (option arguments are taken)
 *
 * @return true on success.
 */
//==============================================================================
static bool parse_options(const char *opts, int argc, char *argv[], int *next)
{
        for (const char *o = opts; *o; o++) {
                switch (*o) {
                case 'c':
                case 'x':
                case 't':
                        if (not set_mode(*o)) {
                                return false;
                        }
                        break;
                case 'z':
                        global->compress = true;
                        break;
                case 'v':
                        global->verbose = true;
                        break;
                case 'o':
                        global->same_owner = false;
                        break;
                case 'f':
                case 'C':
                        if (*next >= argc) {
                                fprintf(stderr, "tar: option requires an argument -- '%c'\n", *o);
                                return false;
                        }
                        if (*o == 'f') {
                                global->archive = argv[(*next)++];
                        } else {
                                global->dir = argv[(*next)++];
                        }
                        break;
                default:
                        fprintf(stderr, "tar: invalid option -- '%c'\n", *o);
                        return false;
                }
        }

        return true;
}

//==============================================================================
/**
 * @brief  Program main function.
 *
 * @param  argc         argument count
 * @param  argv         arguments
 *
 * @return EXIT_SUCCESS on success, EXIT_FAILURE on error.
 */
//==============================================================================
int main(int argc, char *argv[])
{
        global->archive = "-";
        global->same_owner = (geteuid() == 0);

        global->members = calloc(argc, sizeof(char *));
        if (global->members == NULL) {
                fprintf(stderr, "tar: %s\n", strerror(ENOMEM));
                return EXIT_FAILURE;
        }

        int i = 1;
        bool opts_end = false;

        // old style: options in the first argument without '-'
        if ((argc > 1) and (argv[1][0] != '-')) {
                i = 2;
                if (not parse_options(argv[1], argc, argv, &i)) {
                        print_help(argv[0]);
                        return EXIT_FAILURE;
                }
        }

        while (i < argc) {
                const char *arg = argv[i++];

                if (not opts_end and isstreq(arg, "--")) {
                        opts_end = true;

                } else if (not opts_end and (isstreq(arg, "--help") or isstreq(arg, "-h"))) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;

                } else if (not opts_end and (arg[0] == '-') and arg[1]) {
                        if (not parse_options(arg + 1, argc, argv, &i)) {
                                print_help(argv[0]);
                                return EXIT_FAILURE;
                        }

                } else {
                        global->members[global->nmembers++] = (char *)arg;
                }
        }

        if (global->mode == 0) {
                fprintf(stderr, "tar: You must specify one of -c, -x, -t\n");
                print_help(argv[0]);
                return EXIT_FAILURE;
        }

        global->msg = (isstreq(global->archive, "-") and (global->mode == 'c')) ? stderr : stdout;

        global->buf = io_buffer_alloc(IO_BUFFER_SIZE);
        if (global->buf == NULL) {
                fprintf(stderr, "tar: %s\n", strerror(ENOMEM));
                return EXIT_FAILURE;
        }

        bool ok = (global->mode == 'c') ? create() : extract(global->mode == 'x');

        free(global->buf);
        free(global->members);

        return (ok and not global->errors) ? EXIT_SUCCESS : EXIT_FAILURE;
}

/*==============================================================================
  End of file
==============================================================================*/
