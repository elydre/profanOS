/*****************************************************************************\
|   === butterfly.h : 2024 ===                                                |
|                                                                             |
|    Kernel File System v3 header                                  .pi0iq.    |
|                                                                 d"  . `'b   |
|    This file is part of profanOS and is released under          q. /|\  "   |
|    the terms of the GNU General Public License                   `// \\     |
|                                                                  //   \\    |
|   === elydre : https://github.com/elydre/profanOS ===         #######  \\   |
\*****************************************************************************/

#ifndef BUTTERFLY_H
#define BUTTERFLY_H

#include <ktype.h>

#define SECTOR_SIZE 512
#define META_MAXLEN 64

#define LINKS_IN_LOCA ((int) ((SECTOR_SIZE / (sizeof(uint32_t) * 2)) - sizeof(uint32_t)))

#define SID_MAX_SECTOR 0xFFFFFF
#define SID_MAX_DISK   0xFF

#define SID_FORMAT(disk, sector) ((uint32_t) (((disk) << 24) | (sector)))
#define SID_DISK(sid) ((sid) >> 24)
#define SID_SECTOR(sid) ((sid) & 0xFFFFFF)

#define SID_ANONYMIZE(sid) (SID_FORMAT(0xFF, SID_SECTOR(sid)))
#define SID_RESTORE_DISK(sid, parent_sid) (SID_DISK(sid) == 0xFF ? \
            SID_FORMAT(SID_DISK(parent_sid), SID_SECTOR(sid)) : (sid))

#undef UINT32_MAX
#define UINT32_MAX 0xFFFFFFFF

#define SF_HEAD 0xAEFCEBDA // CG - 4836

typedef uint32_t sid_t;

#define SID_NULL 0
#define SID_ROOT SID_FORMAT(0, 1)

#undef SID_IS_SAME
#define SID_IS_SAME(sid1, sid2) (sid1 == sid2)

#undef SID_IS_NULL
#define SID_IS_NULL(sid) SID_IS_SAME(sid, SID_NULL)

extern uint32_t sector_data[SECTOR_SIZE / sizeof(uint32_t)];

///////////////////// VDISK

#define DISK_EXTEND_SIZE SECTOR_SIZE * 512

int  vdisk_init(void);
int  vdisk_create(void *mem, uint32_t size);     // returns a afft id
int  vdisk_add_to_dev(uint32_t afft_id);
void vdisk_destroy(uint32_t afft_id);

int interdisk_init(void);
int interdisk_register_disk(int disk, int afft_id);
int interdisk_write(sid_t sid, void *data, uint32_t size);
int interdisk_read(sid_t sid, void *buffer, uint32_t size);
int interdisk_write_offset(sid_t sid, void *data, uint32_t size, uint32_t offset);
int interdisk_read_offset(sid_t sid, void *buffer, uint32_t size, uint32_t offset);
int interdisk_get_size(int disk, uint32_t *size);
int interdisk_set_size(int disk, uint32_t size);


//////////////////// FS

int filesys_init(void);

//////////////////// SECTOR

int fs_sector_get_unused(int disk, uint32_t count, sid_t *ret);
int fs_sector_note_free(sid_t sid, uint32_t count);
int fs_sector_apply_size(int disk, uint32_t size);
int fs_format_disk(int disk, uint32_t max_size);

//////////////////// CONTAINER

// cnt_init.c
sid_t fs_cnt_init(uint32_t device_id, const char *meta);
int   fs_cnt_meta(sid_t sid, char *buffer, int buffer_size, int replace);

// cnt_delete.c
int fs_cnt_delete(sid_t head_sid);

// cnt_size.c
int      fs_cnt_set_size(uint32_t head_sid, uint32_t size);
uint32_t fs_cnt_get_size(uint32_t head_sid);

// cnt_rw.c
int      fs_cnt_read(sid_t head_sid, void *buf, uint32_t offset, uint32_t size);
int      fs_cnt_write(sid_t head_sid, const void *buf, uint32_t offset, uint32_t size);

/////////////////// USAGE

// usg_tools.c
void    kfu_sep_path(const char *fullpath, char **parent, char **cnt);
void    kfu_draw_tree(sid_t sid, int depth);
void    kfu_dump_sector(sid_t sid);

// usg_dir.c
int     kfu_is_dir(sid_t sid);
int     kfu_dir_add(sid_t dir_sid, sid_t element_sid, const char *name);
sid_t   kfu_dir_create(sid_t parent_sid, const char *name);
int     kfu_dir_get_elm(sid_t dir_sid, uint8_t *buf, uint32_t bsize, uint32_t index, sid_t *sid);

// usg_file.c
int     kfu_is_file(sid_t sid);
sid_t   kfu_file_create(const char *parent, const char *name);

// usg_afft.c
int     kfu_is_afft(sid_t sid);
int     kfu_afft_get_id(sid_t sid);
sid_t   kfu_afft_create(const char *parent, const char *name, uint32_t id);

// usg_ptsid.c
sid_t   kfu_path_to_sid(sid_t from, const char *path);

#endif
