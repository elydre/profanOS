/*****************************************************************************\
|   === usg_file.c : 2024 ===                                                 |
|                                                                             |
|    Kernel-only file manipulation functions                       .pi0iq.    |
|                                                                 d"  . `'b   |
|    This file is part of profanOS and is released under          q. /|\  "   |
|    the terms of the GNU General Public License                   `// \\     |
|                                                                  //   \\    |
|   === elydre : https://github.com/elydre/profanOS ===         #######  \\   |
\*****************************************************************************/

#include <kernel/butterfly.h>
#include <minilib.h>
#include <system.h>

int kfu_is_file(uint32_t dir_sid) {
    if (IS_SID_NULL(dir_sid))
        return 0;

    char *name = fs_cnt_meta(dir_sid, NULL);
    if (name == NULL)
        return 0;

    if (name[0] == 'F') {
        free(name);
        return 1;
    }

    free(name);
    return 0;
}

uint32_t kfu_file_create(const char *parent, const char *name) {
    uint32_t parent_sid;
    uint32_t head_sid;

    parent_sid = kfu_path_to_sid(SID_ROOT, parent);

    if (!kfu_is_dir(parent_sid)) {
        sys_warning("[file_create] Parent %s unreachable");
        return SID_NULL;
    }

    // generate the meta
    char *meta = malloc(META_MAXLEN);
    str_cpy(meta, "F-");
    str_ncpy(meta + 2, name, META_MAXLEN - 3);

    head_sid = fs_cnt_init(SID_DISK(parent_sid), meta);
    free(meta);

    if (IS_SID_NULL(head_sid))
        return SID_NULL;

    // create a link in parent directory
    return kfu_add_element_to_dir(parent_sid, head_sid, name) ? SID_NULL : head_sid;
}
