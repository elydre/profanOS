/*****************************************************************************\
|   === cp.c : 2024 ===                                                       |
|                                                                             |
|    Unix style file copy with features from dd                    .pi0iq.    |
|                                                                 d"  . `'b   |
|    This file is part of profanOS and is released under          q. /|\  "   |
|    the terms of the GNU General Public License                   `// \\     |
|                                                                  //   \\    |
|   === elydre : https://github.com/elydre/profanOS ===         #######  \\   |
\*****************************************************************************/

// @LINK: libpf

#include <profan/syscall.h>
#include <modules/filesys.h>
#include <profan/carp.h>
#include <profan.h>

#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <stdio.h>
#include <fcntl.h>
#include <sys/stat.h>

int64_t atoi_unit(const char *str) {
    // Parse a number with a unit sucpix
    // k, m, g / kb, mb, gb / ko, mo, go
    // no case sensitive, return -1 on error

    int64_t n;

    if (*str < '0' || *str > '9')
        return -1;

    for (n = 0; *str >= '0' && *str <= '9'; str++)
        n = n * 10 + *str - '0';

    if (*str == '\0')
        return n;

    if (strlen(str) > 2)
        return -1;

    switch (str[0]) {
        case 'k':
        case 'K':
            n *= 1024;
            break;
        case 'm':
        case 'M':
            n *= 1024 * 1024;
            break;
        case 'g':
        case 'G':
            n *= 1024 * 1024 * 1024;
            break;
        default:
            return -1;
    }

    if (!*++str)
        return n;

    for (int j = 0; j < 4; j++)
        if (*str == "BbOo"[j])
            return n;

    return -1;
}

const char *dest_check_dir(const char *dst, const char *src) {
    // Check if the destination is a directory
    // If it is, append the source file name to it

    uint32_t sid = profan_path_resolve(dst);

    if (!fu_is_dir(sid))
        return dst;

    char *fullpath, *src_name;

    profan_path_sep(src, NULL, &src_name);
    fullpath = profan_path_join(dst, src_name);
    free(src_name);

    return fullpath;
}

typedef struct {
    const char *src;
    const char *dst;
    uint32_t block_size;
    uint32_t total_copied;
    int max_size;
    int time_it;
    int recursive;
} cp_args_t;

cp_args_t *cp_parse_args(int argc, char **argv) {
    carp_init("[options] <src> <dst>", CARP_FMIN(2));

    carp_register('b', CARP_NEXT_STR, "set the block size (default=4096)");
    carp_register('s', CARP_NEXT_STR, "set copy size limit");
    carp_register('t', CARP_STANDARD, "time the operation");
    carp_register('r', CARP_STANDARD, "copy directories recursively");
    carp_register('R', CARP_STANDARD, "copy directories recursively");

    if (carp_parse(argc, argv))
        exit(1);

    cp_args_t *args = malloc(sizeof(cp_args_t));

    if (carp_isset('b')) {
        int n = atoi_unit(carp_get_str('b'));
        if (n > 0 && n < INT_MAX)
            args->block_size = n;
        else {
            fprintf(stderr, "cp: %s: invalid block size\n", carp_get_str('b'));
            exit(1);
        }
    } else {
        args->block_size = 4096;
    }

    if (carp_isset('s')) {
        int n = atoi_unit(carp_get_str('s'));
        if (n > 0)
            args->max_size = n;
        else {
            fprintf(stderr, "cp: %s: invalid size\n", carp_get_str('s'));
            exit(1);
        }
    } else {
        args->max_size = -1;
    }

    args->total_copied = 0;
    args->time_it = carp_isset('t');
    args->recursive = carp_isset('r') || carp_isset('R');

    args->src = carp_file_next();
    args->dst = dest_check_dir(carp_file_next(), args->src);

    return args;
}

int cp_file(const char *src, const char *dst, cp_args_t *args) {
    int src_fd = open(src, O_RDONLY | O_NODIR);
    if (src_fd == -1) {
        fprintf(stderr, "cp: %s: %m\n", src);
        return 1;
    }

    int dst_fd = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (dst_fd == -1) {
        fprintf(stderr, "cp: %s: %m\n", dst);
        close(src_fd);
        return 1;
    }

    char *buf = malloc(args->block_size);
    if (!buf) {
        fprintf(stderr, "cp: insufficient memory\n");
        close(src_fd);
        close(dst_fd);
        return 1;
    }

    uint32_t to_read, total = 0;
    int ret = 0;
    do {
        to_read = args->block_size;
        if (args->max_size != -1 && total + to_read > (uint32_t) args->max_size)
            to_read = args->max_size - total;

        int n = read(src_fd, buf, to_read);

        if (n == 0)
            break;

        if (n == -1) {
            fprintf(stderr, "cp: %s: %m\n", src);
            ret = 1;
            break;
        }

        if (write(dst_fd, buf, n) != n) {
            fprintf(stderr, "cp: %s: %m\n", dst);
            ret = 1;
            break;
        }

        total += n;
    } while (to_read == args->block_size);

    free(buf);
    close(src_fd);
    close(dst_fd);
    args->total_copied += total;
    return ret;
}

int is_a_subdir(uint32_t tofind, char *path) {
    uint32_t path_sid = profan_path_resolve(path);
    if (SID_IS_SAME(tofind, path_sid))
        return 1;

    if (strcmp(path, "/") == 0)
        return 0;

    char *parent = profan_path_join(path, "..");
    profan_path_simplify(parent);
    int res = is_a_subdir(tofind, parent);
    free(parent);
    return res;
}

int cp_dir(uint32_t base, const char *src, const char *dst, cp_args_t *args);

int cp_dir_element(const char *src, const char *dst, uint32_t sid, cp_args_t *args) {
    if (fu_is_dir(sid))
        return cp_dir(sid, src, dst, args);
    if (!fu_is_file(sid)) {
        fprintf(stderr, "cp: '%s': Not a regular file\n", src);
        return 1;
    }
    return cp_file(src, dst, args);
}

int cp_dir(uint32_t base, const char *src, const char *dst, cp_args_t *args) {
    if (!SID_IS_NULL(profan_path_resolve(dst))) {
        fprintf(stderr, "cp: '%s': Destination already exists\n", dst);
        return 1;
    }

    if (mkdir(dst, 0755)) {
        fprintf(stderr, "cp: Failed to create directory '%s'\n", dst);
        return 1;
    }

    uint32_t *sids;
    char **names;
    int count = fu_dir_get_content(base, &sids, &names);
    if (count < 0) {
        fprintf(stderr, "cp: Failed to read directory '%s'\n", src);
        return 1;
    }

    int ret = 0;
    for (int i = 0; i < count; i++) {
        if (strcmp(names[i], ".") == 0 || strcmp(names[i], "..") == 0)
            continue;

        char *child_src = profan_path_join(src, names[i]);
        char *child_dst = profan_path_join(dst, names[i]);
        if (cp_dir_element(child_src, child_dst, sids[i], args))
            ret = 1;
        free(child_src);
        free(child_dst);
        if (ret)
            break;
    }

    for (int i = 0; i < count; i++)
        profan_kfree(names[i]);
    profan_kfree(names);
    profan_kfree(sids);
    return ret;
}

int main(int argc, char **argv) {
    cp_args_t *args = cp_parse_args(argc, argv);
    uint32_t src_sid = profan_path_resolve(args->src);

    if (SID_IS_NULL(src_sid)) {
        fprintf(stderr, "cp: %s: %m\n", args->src);
        free(args);
        return 1;
    }

    uint32_t debut = args->time_it ? syscall_ms_get() : 0;
    int ret;

    if (fu_is_dir(src_sid)) {
        if (!args->recursive) {
            fprintf(stderr, "cp: %s: is a directory (use -r)\n", args->src);
            free(args);
            return 1;
        }
        if (is_a_subdir(src_sid, (char *) args->dst)) {
            fprintf(stderr, "cp: '%s' is a subdirectory of '%s'\n", args->dst, args->src);
            free(args);
            return 1;
        }
        ret = cp_dir(src_sid, args->src, args->dst, args);
    } else {
        if (!fu_is_file(src_sid)) {
            fprintf(stderr, "cp: '%s': Not a regular file\n", args->src);
            free(args);
            return 1;
        }
        ret = cp_file(args->src, args->dst, args);
    }

    if (args->time_it) {
        int fin = syscall_ms_get();
        fprintf(stderr, "cp: %d bytes copied in %d ms with %d bytes block size\n",
                args->total_copied, fin - debut, args->block_size);
    }

    free(args);
    return ret;
}
