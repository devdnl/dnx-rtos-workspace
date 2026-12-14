/*==============================================================================
File    mv.c

Author  Daniel Zorychta

Brief   Move (rename) files.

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

        Files are renamed by rename(). Between file systems (rename() is not
        possible) files and directories are copied and the source is removed
        when the whole copy succeeded.

==============================================================================*/

/*==============================================================================
  Include files
==============================================================================*/
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/stat.h>
#include <dnx/misc.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define BUFFER_SIZE 8192
#define MAX_DEPTH   32
#define PATH_LEN    256

/*==============================================================================
  Local types, enums definitions
==============================================================================*/

/*==============================================================================
  Local function prototypes
==============================================================================*/
static bool copy_any(const char *src, const char *dst, int depth);
static bool remove_any(const char *path, int depth);

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        u8_t *buf;
        bool no_clobber;
        bool verbose;
        bool same_owner;
        char abs_src[PATH_LEN];
        char abs_dst[PATH_LEN];
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(mv, STACK_DEPTH_MEDIUM);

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
        printf("Usage: %s [-fnv] <source> <destination>\n", name);
        printf("       %s [-fnv] <source>... <directory>\n", name);
        printf("  -f  overwrite existing files (default)\n");
        printf("  -n  do not overwrite existing files\n");
        printf("  -v  verbose\n");
}

//==============================================================================
/**
 * @brief  Print error message.
 *
 * @param  msg          message
 * @param  path         file path
 * @param  err          errno value (0: without description)
 *
 * @return Always false.
 */
//==============================================================================
static bool error(const char *msg, const char *path, int err)
{
        if (err) {
                fprintf(stderr, "mv: %s '%s': %s\n", msg, path, strerror(err));
        } else {
                fprintf(stderr, "mv: %s '%s'\n", msg, path);
        }

        return false;
}

//==============================================================================
/**
 * @brief  Allocate I/O buffer aligned to data cache line (DMA transfers
 *         without bounce buffers).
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
 * @param  dir          directory
 * @param  name         file name
 *
 * @return Allocated path or NULL on error.
 */
//==============================================================================
static char *path_join(const char *dir, const char *name)
{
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
 * @brief  Last component of path (trailing '/' ignored).
 *
 * @param  path         path
 *
 * @return Allocated name or NULL on error.
 */
//==============================================================================
static char *base_name(const char *path)
{
        size_t len = strlen(path);
        while ((len > 1) and (path[len - 1] == '/')) {
                len--;
        }

        size_t start = len;
        while ((start > 0) and (path[start - 1] != '/')) {
                start--;
        }

        return strndup(path + start, len - start);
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
 * @brief  Read directory entry names (read before changes of directory).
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

        if (names and dirent) {
                for (size_t i = 0; i < cnt; i++) {
                        free(names[i]);
                }
                free(names);
                names = NULL;
        }

        if (names == NULL) {
                errno = ENOMEM;
        }

        return names;
}

//==============================================================================
/**
 * @brief  Free names array.
 *
 * @param  names        names
 */
//==============================================================================
static void free_names(char **names)
{
        for (size_t i = 0; names[i]; i++) {
                free(names[i]);
        }

        free(names);
}

//==============================================================================
/**
 * @brief  Restore mode and owner of copied file (errors are ignored: file
 *         systems without permissions).
 *
 * @param  path         file path
 * @param  st           status of source
 */
//==============================================================================
static void copy_attributes(const char *path, const struct stat *st)
{
        if (global->same_owner) {
                chown(path, st->st_uid, st->st_gid);
        }

        chmod(path, st->st_mode & 07777);
}

//==============================================================================
/**
 * @brief  Copy regular file.
 *
 * @param  src          source path
 * @param  dst          destination path
 * @param  st           source status
 *
 * @return true on success.
 */
//==============================================================================
static bool copy_file(const char *src, const char *dst, const struct stat *st)
{
        FILE *in = fopen(src, "r");
        if (in == NULL) {
                return error("cannot open", src, errno);
        }

        FILE *out = fopen(dst, "w");
        if (out == NULL) {
                int err = errno;
                fclose(in);
                return error("cannot create", dst, err);
        }

        bool ok = true;

        while (ok) {
                size_t n = fread(global->buf, 1, BUFFER_SIZE, in);
                if (n == 0) {
                        if (ferror(in)) {
                                ok = error("cannot read", src, errno);
                        }
                        break;
                }

                if (fwrite(global->buf, 1, n, out) != n) {
                        ok = error("cannot write", dst, errno);
                }
        }

        fclose(in);

        if ((fclose(out) != 0) and ok) {
                ok = error("cannot write", dst, errno);
        }

        if (ok) {
                copy_attributes(dst, st);
        } else {
                remove(dst);
        }

        return ok;
}

//==============================================================================
/**
 * @brief  Copy directory and its content.
 *
 * @param  src          source directory
 * @param  dst          destination directory (must not exist)
 * @param  st           source status
 * @param  depth        recursion depth
 *
 * @return true on success.
 */
//==============================================================================
static bool copy_dir(const char *src, const char *dst, const struct stat *st, int depth)
{
        if (depth > MAX_DEPTH) {
                return error("directory nesting too deep", src, 0);
        }

        if (mkdir(dst, (st->st_mode & 0777) | 0700) != 0) {
                return error("cannot create directory", dst, errno);
        }

        char **names = read_names(src);
        if (names == NULL) {
                return error("cannot read directory", src, errno);
        }

        bool ok = true;

        for (size_t i = 0; ok and names[i]; i++) {
                char *s = path_join(src, names[i]);
                char *d = path_join(dst, names[i]);

                if (s and d) {
                        ok = copy_any(s, d, depth + 1);
                } else {
                        ok = error("cannot copy", names[i], ENOMEM);
                }

                free(s);
                free(d);
        }

        free_names(names);

        if (ok) {
                copy_attributes(dst, st);
        }

        return ok;
}

//==============================================================================
/**
 * @brief  Copy file or directory.
 *
 * @param  src          source path
 * @param  dst          destination path
 * @param  depth        recursion depth
 *
 * @return true on success.
 */
//==============================================================================
static bool copy_any(const char *src, const char *dst, int depth)
{
        struct stat st;
        if (stat(src, &st) != 0) {
                return error("cannot stat", src, errno);
        }

        if (S_ISDIR(st.st_mode)) {
                return copy_dir(src, dst, &st, depth);
        } else if (S_ISREG(st.st_mode)) {
                return copy_file(src, dst, &st);
        } else {
                return error("cannot move special file between file systems", src, 0);
        }
}

//==============================================================================
/**
 * @brief  Remove file or directory with content.
 *
 * @param  path         path
 * @param  depth        recursion depth
 *
 * @return true on success.
 */
//==============================================================================
static bool remove_any(const char *path, int depth)
{
        struct stat st;
        if (stat(path, &st) != 0) {
                return error("cannot stat", path, errno);
        }

        if (S_ISDIR(st.st_mode)) {
                if (depth > MAX_DEPTH) {
                        return error("directory nesting too deep", path, 0);
                }

                char **names = read_names(path);
                if (names == NULL) {
                        return error("cannot read directory", path, errno);
                }

                bool ok = true;
                for (size_t i = 0; ok and names[i]; i++) {
                        char *sub = path_join(path, names[i]);
                        ok = sub ? remove_any(sub, depth + 1) : error("cannot remove", names[i], ENOMEM);
                        free(sub);
                }

                free_names(names);

                if (not ok) {
                        return false;
                }
        }

        if (remove(path) != 0) {
                return error("cannot remove", path, errno);
        }

        return true;
}

//==============================================================================
/**
 * @brief  Move file or directory.
 *
 * @param  src          source path
 * @param  dst          destination path (final name)
 *
 * @return true on success.
 */
//==============================================================================
static bool move(const char *src, const char *dst)
{
        struct stat sst;
        if (stat(src, &sst) != 0) {
                return error("cannot stat", src, errno);
        }

        bool src_abs = abs_path(src, global->abs_src, PATH_LEN);
        bool dst_abs = abs_path(dst, global->abs_dst, PATH_LEN);

        if (src_abs and dst_abs) {
                if (isstreq(global->abs_src, global->abs_dst)) {
                        return error("source and destination are the same file", src, 0);
                }

                size_t len = strlen(global->abs_src);
                if (S_ISDIR(sst.st_mode) and (strncmp(global->abs_src, global->abs_dst, len) == 0) and
                        ((global->abs_dst[len] == '/') or (len == 1))) {
                        return error("cannot move directory into itself", src, 0);
                }
        }

        struct stat dst_st;
        bool exists = (stat(dst, &dst_st) == 0);

        if (exists) {
                if (global->no_clobber) {
                        return true;
                }

                if (S_ISDIR(dst_st.st_mode) and not S_ISDIR(sst.st_mode)) {
                        return error("cannot overwrite directory", dst, 0);
                }

                if (not S_ISDIR(dst_st.st_mode) and S_ISDIR(sst.st_mode)) {
                        return error("cannot overwrite non-directory with directory", dst, 0);
                }
        }

        if (rename(src, dst) == 0) {
                if (global->verbose) {
                        printf("renamed '%s' -> '%s'\n", src, dst);
                }
                return true;
        }

        int err = errno;

        // existing destination: file is replaced, empty directory is removed
        if (exists and ((err == EEXIST) or (err == ENOTEMPTY) or (err == EISDIR))) {
                if (remove(dst) != 0) {
                        return error("cannot overwrite", dst, errno);
                }

                exists = false;

                if (rename(src, dst) == 0) {
                        if (global->verbose) {
                                printf("renamed '%s' -> '%s'\n", src, dst);
                        }
                        return true;
                }

                err = errno;
        }

        // other file system: copy and remove
        if (err != EXDEV) {
                return error("cannot move", src, err);
        }

        if (exists) {
                if (S_ISDIR(dst_st.st_mode)) {
                        char **names = read_names(dst);
                        bool empty = names and (names[0] == NULL);
                        if (names) {
                                free_names(names);
                        }
                        if (not empty) {
                                return error("cannot overwrite, directory not empty", dst, 0);
                        }
                }

                if (remove(dst) != 0) {
                        return error("cannot overwrite", dst, errno);
                }
        }

        if (not copy_any(src, dst, 0)) {
                // partial copy is removed, source is kept
                if (S_ISDIR(sst.st_mode)) {
                        remove_any(dst, 0);
                }
                return false;
        }

        if (not remove_any(src, 0)) {
                return false;
        }

        if (global->verbose) {
                printf("copied '%s' -> '%s', removed '%s'\n", src, dst, src);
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
        int first = 1;

        for (; (first < argc) and (argv[first][0] == '-') and argv[first][1]; first++) {
                if (isstreq(argv[first], "--")) {
                        first++;
                        break;
                }

                if (isstreq(argv[first], "--help") or isstreq(argv[first], "-h")) {
                        print_help(argv[0]);
                        return EXIT_SUCCESS;
                }

                for (const char *o = &argv[first][1]; *o; o++) {
                        switch (*o) {
                        case 'f':
                                global->no_clobber = false;
                                break;
                        case 'n':
                                global->no_clobber = true;
                                break;
                        case 'v':
                                global->verbose = true;
                                break;
                        default:
                                fprintf(stderr, "mv: invalid option -- '%c'\n", *o);
                                print_help(argv[0]);
                                return EXIT_FAILURE;
                        }
                }
        }

        int nsrc = argc - first - 1;
        if (nsrc < 1) {
                print_help(argv[0]);
                return EXIT_FAILURE;
        }

        const char *dst = argv[argc - 1];
        struct stat st;
        bool dst_dir = (stat(dst, &st) == 0) and S_ISDIR(st.st_mode);

        if ((nsrc > 1) and not dst_dir) {
                fprintf(stderr, "mv: target '%s' is not a directory\n", dst);
                return EXIT_FAILURE;
        }

        global->same_owner = (geteuid() == 0);
        global->buf = io_buffer_alloc(BUFFER_SIZE);
        if (global->buf == NULL) {
                fprintf(stderr, "mv: %s\n", strerror(ENOMEM));
                return EXIT_FAILURE;
        }

        bool ok = true;

        for (int i = first; i < argc - 1; i++) {
                const char *src = argv[i];

                if (dst_dir) {
                        char *name = base_name(src);
                        char *target = name ? path_join(dst, name) : NULL;

                        if (target) {
                                ok = move(src, target) and ok;
                        } else {
                                ok = error("cannot move", src, ENOMEM);
                        }

                        free(name);
                        free(target);

                } else {
                        ok = move(src, dst) and ok;
                }
        }

        free(global->buf);

        return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

/*==============================================================================
  End of file
==============================================================================*/
