/*****************************************************************************\
|   === fmopen.c : 2024 ===                                                   |
|                                                                             |
|    Unix file manipulation compatibility layer as module          .pi0iq.    |
|                                                                 d"  . `'b   |
|    This file is part of profanOS and is released under          q. /|\  "   |
|    the terms of the GNU General Public License                   `// \\     |
|                                                                  //   \\    |
|   === elydre : https://github.com/elydre/profanOS ===         #######  \\   |
\*****************************************************************************/

#define FMOPEN_LIB_C

#define INCLUDE_FROM_FMOPEN
#include <modules/socket.h>

#include <kernel/butterfly.h>
#include <kernel/process.h>
#include <kernel/afft.h>
#include <minilib.h>
#include <system.h>

#include <unistd.h> // for SEEK_SET, SEEK_CUR, SEEK_END
#include <fcntl.h>  // for flags
#include <errno.h>

#define PIPE_BUF_SIZE 8192
#define PIPE_MAX      256
#define PIPE_MAX_REF  12

#define PIPE_WAKEUP_ON_NONE  0
#define PIPE_WAKEUP_ON_READ  1
#define PIPE_WAKEUP_ON_WRITE 2

typedef struct pipe_data_t {
    uint8_t *buf;

    uint32_t buf_start;
    uint32_t buf_end;
    uint32_t buf_count;

    int reader_count;
    int writer_count;

    int wakeupme[PIPE_MAX_REF + 1];
    int wakeup_on;
} pipe_data_t;

pipe_data_t *open_pipes;

#define MAX_FD ((int)(0x1000 / sizeof(fd_data_t)))

static inline fd_data_t *fm_fd_to_data(int fd) {
    if (fd < 0 || fd >= MAX_FD)
        return NULL;
    return (fd_data_t *) (0xB0000000 + fd * sizeof(fd_data_t));
}

static fd_data_t *fm_get_free_fd(int *fd) {
    for (int i = 0; i < MAX_FD; i++) {
        fd_data_t *fd_data = fm_fd_to_data(i);
        if (fd_data->type == TYPE_FREE) {
            if (fd != NULL)
                *fd = i;
            return fd_data;
        }
    }
    if (fd != NULL)
        *fd = -1;
    return NULL;
}

static pipe_data_t *fm_get_free_pipe(void) {
    for (int i = 0; i < PIPE_MAX; i++) {
        if (open_pipes[i].buf == NULL)
            return open_pipes + i;
    }
    return NULL;
}

static int fm_close_data(fd_data_t *fd_data) {
    if (fd_data == NULL || fd_data->type == TYPE_FREE)
        return -EBADF;

    if (fd_data->type == TYPE_DIR)
        free(fd_data->path);

    else if (fd_data->type == TYPE_SOCK)
        socket_close_id_call(fd_data->sock_id);

    else if (fd_data->type == TYPE_PPRD || fd_data->type == TYPE_PPWR) {
        pipe_data_t *pipe = fd_data->pipe;

        if (fd_data->type == TYPE_PPRD)
            pipe->reader_count--;
        else
            pipe->writer_count--;

        if (pipe->wakeup_on != PIPE_WAKEUP_ON_NONE) {
            for (int i = 0; pipe->wakeupme[i] != -1; i++) {
                kprintf_serial("wakeup d %d\n", pipe->wakeupme[i]);
                process_wakeup(pipe->wakeupme[i], 0);
            }
            pipe->wakeup_on = PIPE_WAKEUP_ON_NONE;
        }

        if (pipe->reader_count == 0 && pipe->writer_count == 0) {
            free(pipe->buf);
            pipe->buf = NULL;
        }
    }

    fd_data->type = TYPE_FREE;
    return 0;
}

int __atdeath(int pid) {
    // get the physical address of the fd table
    scuba_dir_t *dir = process_get_dir(pid);
    fd_data_t *fd_table = scuba_get_phys(dir, (void *) 0xB0000000);

    if (fd_table == NULL) {
        sys_error("[fm_atdeath] Failed to get fd table for pid %d", pid);
        return -1;
    }

    for (int i = 0; i < MAX_FD; i++) {
        if (fd_table[i].type == TYPE_FREE)
            continue;
        fm_close_data(fd_table + i);
    }

    return 0;
}

int fm_close(int fd) {
    return fm_close_data(fm_fd_to_data(fd));
}

static uint32_t create_new_file(const char *path) {
    char *parent = NULL;
    char *cnt    = NULL;

    kfu_sep_path(path, &parent, &cnt);
    uint32_t sid = kfu_file_create(parent, cnt);

    free(parent);
    free(cnt);

    return sid;
}

int fm_reopen(int fd, const char *abs_path, int flags) {
    // return fd or -errno

    fm_close(fd);

    fd_data_t *fd_data;

    uint32_t sid = kfu_path_to_sid(SID_ROOT, abs_path);
    int access = flags & O_ACCMODE;

    if (IS_SID_NULL(sid)) {
        if (!(O_CREAT & flags))
            return -ENOENT;

        if (O_DIRECTORY & flags)
            return -ENOENT;

        sid = create_new_file(abs_path);
        if (IS_SID_NULL(sid))
            return -EACCES;
    } else {
        if (O_EXCL & flags)
            return -EEXIST;

        if (kfu_is_dir(sid)) {
            if (access != O_RDONLY ||
                flags & O_NODIR    ||
                flags & O_TRUNC    ||
                flags & O_APPEND   ||
                flags & O_CREAT
            ) return -EISDIR;
        } else if (flags & O_DIRECTORY) {
            return -ENOTDIR;
        }
    }

    if (fd < 0)
        fd_data = fm_get_free_fd(&fd);
    else
        fd_data = fm_fd_to_data(fd);

    if (fd < 0) {
        return -EMFILE;
    }

    fd_data->flags = flags;
    fd_data->sid = sid;

    if (kfu_is_file(sid)) {
        if (flags & O_TRUNC)
            fs_cnt_set_size(sid, 0);
        fd_data->type = TYPE_FILE;
        fd_data->offset = (flags & O_APPEND) ? fs_cnt_get_size(sid) : 0;
    } else if (kfu_is_dir(sid)) {
        fd_data->type = TYPE_DIR;
        fd_data->path = malloc(str_len(abs_path) + 1);
        str_cpy(fd_data->path, abs_path);
    } else if (kfu_is_afft(sid)) {
        int afft_id = kfu_afft_get_id(sid);

        if (afft_id < 0) {
            fd_data->type = TYPE_FREE;
            sys_warning("[fm_reopen] Failed to get AFFT ID for %s", abs_path);
            return -EACCES;
        }

        fd_data->type = TYPE_AFFT;
        fd_data->afft_id = afft_id;
        fd_data->offset = 0;
    } else {
        sys_warning("[fm_reopen] unknown file type for %s", abs_path);
        return -EACCES;
    }

    return fd;
}

int fm_pread(int fd, uint8_t *buf, uint32_t size, int offset) {
    int read_count, sync = 0;
    uint32_t tmp;

    fd_data_t *fd_data = fm_fd_to_data(fd);

    if (fd_data == NULL)
        return -EBADF;

    if (size == 0)
        return 0;

    if (offset < 0) {
        offset = fd_data->offset;
        sync = 1;
    }

    switch (fd_data->type) {
        case TYPE_DIR:
            return -EISDIR;

        case TYPE_SOCK:
            recvfrom_arg_t args = {
                .sockfd = fd,
                .buf = buf,
                .len = size,
                .flags = 0,
                .src_addr = NULL,
                .addrlen = NULL
            };
            return socket_recvfrom_call(&args);

        case TYPE_FILE:
            tmp = fs_cnt_get_size(fd_data->sid);
            if ((uint32_t) offset > tmp)
                return -EINVAL;
            if (offset + size > tmp)
                size = tmp - offset;
            read_count = fs_cnt_read(fd_data->sid, buf, offset, size) ? -1 : (int) size;
            break;

        case TYPE_AFFT:
            read_count = afft_read(fd_data->afft_id, buf, offset, size);
            if (read_count < 0)
                return -EIO;
            break;

        case TYPE_PPRD:
            pipe_data_t *pipe = fd_data->pipe;

            // kprintf_serial("pipe read (size = %d)\n", size);

            int pid = process_get_pid();

            uint32_t avariable;
            read_count = 0;

            while (pipe->buf_count == 0) {
                if (fd_data->flags & O_NONBLOCK) {
                    kprintf_serial("pipe read nonblock\n");
                    return 0;
                }

                if (pipe->writer_count == 0) {
                    kprintf_serial("pipe read, no writers\n");
                    return 0;
                }

                if (pipe->wakeup_on == PIPE_WAKEUP_ON_READ) {
                    kprintf_serial("wakeup read makes no sense...\n");
                    while (1);
                } else if (pipe->wakeup_on == PIPE_WAKEUP_ON_WRITE) {
                    int i;
                    for (i = 0; pipe->wakeupme[i] != -1 && pipe->wakeupme[i] != pid && i < PIPE_MAX_REF; i++);
                    if (i == PIPE_MAX_REF) {
                        kprintf_serial("to mutch refs...\n");
                        while (1);
                    }
                    if (pipe->wakeupme[i] == -1) {
                        pipe->wakeupme[i] = pid;
                        pipe->wakeupme[i + 1] = -1;
                    }
                } else {
                    pipe->wakeup_on = PIPE_WAKEUP_ON_WRITE;
                    pipe->wakeupme[0] = pid;
                    pipe->wakeupme[1] = -1;
                }

                kprintf_serial("sleep r %d\n", pid);
                process_sleep(pid, 10000); // (uint32_t) -1);
            }

            avariable = pipe->buf_count;
            if (avariable > size) {
                avariable = size;
            }

            pipe->buf_count -= avariable;

            uint32_t i;
            for (i = pipe->buf_start; avariable; avariable--) {
                buf[read_count++] = pipe->buf[i++];
                if (i == PIPE_BUF_SIZE)
                    i = 0;
            }

            pipe->buf_start = i;

            // kprintf_serial("pipe read -> %d\n", read_count);

            if (pipe->wakeup_on == PIPE_WAKEUP_ON_READ) {
                for (int i = 0; pipe->wakeupme[i] != -1; i++) {
                    kprintf_serial("wakeup r %d\n", pipe->wakeupme[i]);
                    process_wakeup(pipe->wakeupme[i], 0);
                }
                pipe->wakeup_on = PIPE_WAKEUP_ON_NONE;
            }

            break;

        default:
            return -EBADF;
    }

    if (sync)
        fd_data->offset += read_count;

    return read_count;
}

int fm_pwrite(int fd, uint8_t *buf, uint32_t size, int offset) {
    int write_count, sync = 0;

    fd_data_t *fd_data = fm_fd_to_data(fd);

    if (fd_data == NULL)
        return -EBADF;

    if (size == 0)
        return 0;

    if (offset < 0) {
        offset = fd_data->offset;
        sync = 1;
    }

    switch (fd_data->type) {
        case TYPE_DIR:
            return -EISDIR;

        case TYPE_SOCK:
            sendto_arg_t args = {
                .sockfd = fd,
                .buf = buf,
                .len = size,
                .flags = 0,
                .dest_addr = NULL,
                .addrlen = 0
            };
            return socket_sendto_call(&args);

        case TYPE_FILE:
            if (offset + size > fs_cnt_get_size(fd_data->sid))
                fs_cnt_set_size(fd_data->sid, offset + size);
            write_count = fs_cnt_write(fd_data->sid, buf, offset, size) ? 0 : size;
            break;

        case TYPE_AFFT:
            write_count = afft_write(fd_data->afft_id, buf, offset, size);
            if (write_count < 0)
                return -EIO;
            break;

        case TYPE_PPWR:
            pipe_data_t *pipe = fd_data->pipe;
            uint32_t avariable;
            int pid = process_get_pid();
            write_count = 0;
            // kprintf_serial("pipe write %d\n", size);

            do {
                while (pipe->buf_count == PIPE_BUF_SIZE) {
                    if (pipe->reader_count == 0) {
                        // TODO: send SIGPIPE
                        kprintf_serial("EPIPE\n");
                        return -EPIPE;
                    }

                    if (fd_data->flags & O_NONBLOCK) {
                        kprintf_serial("pipe write -> %d (nonblock)\n", write_count);
                        goto end_pipe;
                    }

                    if (pipe->wakeup_on == PIPE_WAKEUP_ON_WRITE) {
                        for (int i = 0; pipe->wakeupme[i] != -1; i++) {
                            kprintf_serial("wakeup ww %d\n", pipe->wakeupme[i]);
                            process_wakeup(pipe->wakeupme[i], 0);
                        }
                        goto first_wakeup_read;
                    } else if (pipe->wakeup_on == PIPE_WAKEUP_ON_READ) {
                        int i;
                        for (i = 0; pipe->wakeupme[i] != -1 && pipe->wakeupme[i] != pid && i < PIPE_MAX_REF; i++);
                        if (i == PIPE_MAX_REF) {
                            kprintf_serial("to mutch refs...\n");
                            while (1);
                        }
                        if (pipe->wakeupme[i] == -1) {
                            pipe->wakeupme[i] = pid;
                            pipe->wakeupme[i + 1] = -1;
                        }
                    } else {
                        first_wakeup_read:
                        pipe->wakeup_on = PIPE_WAKEUP_ON_READ;
                        pipe->wakeupme[0] = pid;
                        pipe->wakeupme[1] = -1;
                    }

                    kprintf_serial("sleep w %d\n", pid);
                    process_sleep(pid, 10000); // (uint32_t) -1);
                }

                avariable = PIPE_BUF_SIZE - pipe->buf_count;
                if (avariable > size - write_count) {
                    avariable = size - write_count;
                }

                pipe->buf_count += avariable;

                uint32_t i;
                for (i = pipe->buf_end; avariable; avariable--) {
                    pipe->buf[i++] = buf[write_count++];
                    if (i == PIPE_BUF_SIZE)
                        i = 0;
                }

                pipe->buf_end = i;

            } while (write_count < (int) size);

            // kprintf_serial("pipe write -> %d\n", write_count);
            end_pipe:

            if (pipe->wakeup_on == PIPE_WAKEUP_ON_WRITE) {
                for (int i = 0; pipe->wakeupme[i] != -1; i++) {
                    kprintf_serial("wakeup w %d\n", pipe->wakeupme[i]);
                    process_wakeup(pipe->wakeupme[i], 0);
                }
                pipe->wakeup_on = PIPE_WAKEUP_ON_NONE;
            }

            break;
        default:
            return -EBADF;
    }

    if (sync)
        fd_data->offset += write_count;

    return write_count;
}

int fm_lseek(int fd, int offset, int whence) {
    fd_data_t *fd_data = fm_fd_to_data(fd);
    int new_offset;

    if (fd_data == NULL)
        return -EBADF;

    if (fd_data->type != TYPE_FILE)
        return -ESPIPE;

    new_offset = fd_data->offset;

    switch (whence) {
        case SEEK_SET:
            new_offset = offset;
            break;
        case SEEK_CUR:
            new_offset += offset;
            break;
        case SEEK_END:
            new_offset = fs_cnt_get_size(fd_data->sid) + offset;
            break;
        default:
            return -EINVAL;
    }

    if (new_offset < 0)
        return -EINVAL;

    fd_data->offset = new_offset;

    return new_offset;
}

int fm_dup2(int fd, int new_fd) {
    fd_data_t *fd_data = fm_fd_to_data(fd);

    if (fd_data == NULL || fd_data->type == TYPE_FREE)
        return -EBADF;

    fd_data_t *new_data = fm_fd_to_data(new_fd);

    if (new_data == NULL)
        return -EBADF;

    if (new_data->type != TYPE_FREE && fm_close(new_fd) < 0)
        return -EBADF;

    new_data->flags = fd_data->flags;
    new_data->type = fd_data->type;
    new_data->sid = fd_data->sid;

    switch (fd_data->type) {
        case TYPE_DIR:
            int len = str_len(fd_data->path);
            new_data->path = malloc(len + 1);
            str_cpy(new_data->path, fd_data->path);
            break;

        case TYPE_FILE:
            new_data->offset = fd_data->offset;
            break;

        case TYPE_SOCK:
            socket_inc_ref_call(fd_data->sock_id);
            break;

        case TYPE_AFFT:
            new_data->afft_id = fd_data->afft_id;
            new_data->offset = fd_data->offset;
            break;

        case TYPE_PPRD:
            fd_data->pipe->reader_count++;
            new_data->pipe = fd_data->pipe;
            break;

        case TYPE_PPWR:
            fd_data->pipe->writer_count++;
            new_data->pipe = fd_data->pipe;
            break;

        default:
            return -EBADF;
    }

    return new_fd;
}

int fm_dup(int fd) {
    int new_fd;
    fm_get_free_fd(&new_fd);

    if (new_fd < 0)
        return -EMFILE;

    return fm_dup2(fd, new_fd);
}

int fm_pipe(int fd[2]) {
    fd_data_t *fd_data[2];

    pipe_data_t *pipe = fm_get_free_pipe();
    if (pipe == NULL)
        return -EMFILE;

    pipe->buf = calloc(PIPE_BUF_SIZE);
    if (pipe->buf == NULL)
        return -ENOMEM;

    pipe->buf_start = 0;
    pipe->buf_end = 0;
    pipe->buf_count = 0;

    pipe->writer_count = 1;
    pipe->reader_count = 1;

    pipe->wakeupme[0] = -1;
    pipe->wakeup_on = PIPE_WAKEUP_ON_NONE;

    fd_data[0] = fm_get_free_fd(&fd[0]);
    if (fd_data[0] == NULL)
        return -EMFILE;
    fd_data[0]->type = TYPE_PPRD;

    fd_data[1] = fm_get_free_fd(&fd[1]);
    if (fd_data[1] == NULL) {
        fd_data[0]->type = TYPE_FREE;
        return -EMFILE;
    }
    fd_data[1]->type = TYPE_PPWR;

    fd_data[0]->flags = O_RDONLY;
    fd_data[1]->flags = O_WRONLY;

    fd_data[0]->pipe = pipe;
    fd_data[1]->pipe = pipe;

    fd_data[0]->sid = SID_NULL;
    fd_data[1]->sid = SID_NULL;

    return 0;
}

int fm_isafft(int fd) {
    fd_data_t *fd_data = fm_fd_to_data(fd);

    if (fd_data == NULL || fd_data->type == TYPE_FREE)
        return -EBADF;

    return fd_data->type == TYPE_AFFT;
}

int fm_isfile(int fd) {
    fd_data_t *fd_data = fm_fd_to_data(fd);

    if (fd_data == NULL || fd_data->type == TYPE_FREE)
        return -EBADF;

    return fd_data->type == TYPE_FILE;
}

int fm_issock(int fd) {
    fd_data_t *fd_data = fm_fd_to_data(fd);

    if (fd_data == NULL || fd_data->type == TYPE_FREE)
        return -EBADF;

    return fd_data->type == TYPE_SOCK;
}

int fm_fcntl(int fd, int cmd, int arg) {
    fd_data_t *fd_data = fm_fd_to_data(fd);
    if (fd_data == NULL || fd_data->type == TYPE_FREE)
        return -EBADF;

    switch (cmd) {
        case F_DUPFD:
            for (int i = fd; i < MAX_FD; i++) {
                fd_data_t *fd_data = fm_fd_to_data(i);
                if (fd_data->type != TYPE_FREE)
                    continue;
                if (fm_dup2(fd, i) < 0)
                    return -EBADF;
                return i;
            }
            return -EMFILE;
        case F_GETFD:
            return 0;
        case F_SETFD:
            return 0;
        case F_GETFL:
            return fd_data->flags;
        case F_SETFL:
            fd_data->flags = arg;
            return 0;
        case F_GETLK:
            return -0xFFFF;
        case F_SETLK:
            return -0xFFFF;
        case F_SETLKW:
            return -0xFFFF;
        default:
            return -0xFFFF;
    }
}

uint32_t fm_get_sid(int fd) {
    fd_data_t *fd_data = fm_fd_to_data(fd);

    if (fd_data == NULL || fd_data->type == TYPE_FREE)
        return SID_NULL;

    return fd_data->sid;
}

const char *fm_get_path(int fd) {
    fd_data_t *fd_data = fm_fd_to_data(fd);

    if (fd_data == NULL || fd_data->type != TYPE_DIR)
        return NULL;

    return fd_data->path;
}

int fm_declare_child(int pid) {
    // add pid to all pipes

    for (int i = 0; i < MAX_FD; i++) {
        fd_data_t *fd_data = fm_fd_to_data(i);

        if (!fd_data)
            continue;

        if (fd_data->type == TYPE_PPRD)
            fd_data->pipe->reader_count++;

        if (fd_data->type == TYPE_PPWR)
            fd_data->pipe->writer_count++;

        if (fd_data->type == TYPE_SOCK)
            socket_inc_ref_call(fd_data->sock_id);
    }

    return 0;
}

int fm_get_fd_rw(int fd) {
    fd_data_t *data = fm_fd_to_data(fd);
    if (!data)
        return -1;
    switch (data->type) {
        case TYPE_SOCK:
            return socket_get_rw_call(data->sock_id);
        case TYPE_FILE:
            return FM_READ | FM_WRITE;
        case TYPE_PPRD:
            return data->pipe->buf_count ? FM_READ : 0;
        case TYPE_PPWR:
            return data->pipe->buf_count != PIPE_BUF_SIZE ? FM_WRITE : 0;
        case TYPE_DIR:
            return 0; // ?
        /*case TYPE_AFFT:
            if (data->afft_id >= AFFT_MAX)
                return -1;
            return (g_afft_funcs[data->afft_id].read  ? FM_READ  : 0 |
                    g_afft_funcs[data->afft_id].write ? FM_WRITE : 0);*/
        default:
            return -1;
    }
}

int __init(void) {
    open_pipes = calloc(PIPE_MAX * sizeof(pipe_data_t));

    // open default fds
    return (
        fm_reopen(0, "/dev/kterm", O_RDONLY) < 0 ||
        fm_reopen(1, "/dev/kterm", O_WRONLY) < 0 ||
        fm_reopen(2, "/dev/kterm", O_WRONLY) < 0
    );
}

void *__module_func_array[] = {
    (void *) 0xF3A3C4D4, // magic
    fm_close,
    fm_reopen,
    fm_pread,
    fm_pwrite,
    fm_lseek,
    fm_dup2,
    fm_dup,
    fm_pipe,
    fm_isafft,
    fm_isfile,
    fm_issock,
    fm_fcntl,
    fm_get_sid,
    fm_get_path,
    fm_declare_child,
    fm_get_free_fd,
    fm_fd_to_data,
    fm_get_fd_rw,
};
