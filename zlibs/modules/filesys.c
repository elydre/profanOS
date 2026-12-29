/*****************************************************************************\
|   === filesys.c : 2024 ===                                                  |
|                                                                             |
|    File System extension module (wiki/lib_filesys)               .pi0iq.    |
|                                                                 d"  . `'b   |
|    This file is part of profanOS and is released under          q. /|\  "   |
|    the terms of the GNU General Public License                   `// \\     |
|                                                                  //   \\    |
|   === elydre : https://github.com/elydre/profanOS ===         #######  \\   |
\*****************************************************************************/

#include <kernel/butterfly.h>
#include <minilib.h>
#include <system.h>

/********************************************
 *                                         *
 *      Standard directory operations      *
 *                                         *
********************************************/

/*
DIR STRUCTURE
    [size](4)
    [sid1](8) [name1 offset](4)
    [sid2](8) [name2 offset](4)
    ...
    [sidN](8) [nameN offset](4)
    ...
    [name1](N)
    [name2](N)
    ...
    [nameN](N)
*/

int fu_dir_get_size(sid_t dir_sid) {
    if (!kfu_is_dir(dir_sid))
        return -1;

    // read the directory and get size
    uint32_t size = fs_cnt_get_size(dir_sid);
    if (size == UINT32_MAX || size < sizeof(uint32_t))
        return -2;

    // read the directory
    uint32_t count;

    if (fs_cnt_read(dir_sid, &count, 0, sizeof(uint32_t)))
        return -2;

    return count;
}

int fu_dir_get_content(sid_t dir_sid, sid_t **ids, char ***names) {
    if (!kfu_is_dir(dir_sid))
        return -1;

    sid_t sid;
    int offset;

    uint32_t size = fs_cnt_get_size(dir_sid);
    if (size == UINT32_MAX || size < sizeof(uint32_t)) {
        return -2;
    }

    uint8_t *buf = malloc(size);
    if (fs_cnt_read(dir_sid, buf, 0, size)) {
        free(buf);
        return -2;
    }

    // get the number of elements
    uint32_t count;
    count = *(uint32_t *) buf;

    if (count == 0 || ids == NULL || names == NULL) {
        free(buf);
        return count;
    }

    // get the elements
    *ids = malloc(sizeof(sid_t) * count);
    *names = malloc(sizeof(char *) * count);

    for (uint32_t i = 0; i < count; i++) {
        offset = kfu_dir_get_elm(dir_sid, buf, size, i, &sid);
        if (offset <= 0) {
            free(*ids);
            free(*names);
            free(buf);
            return -2;
        }

        (*ids)[i] = sid;
        (*names)[i] = malloc(str_len((char *) buf + offset) + 1);
        str_copy((*names)[i], (char *) buf + offset);
    }

    free(buf);

    return count;
}

int fu_remove_from_dir(sid_t dir_sid, sid_t element_sid) {
    if (!kfu_is_dir(dir_sid))
        return -1;

    // read the directory and get size
    uint32_t size = fs_cnt_get_size(dir_sid);
    if (size == UINT32_MAX || size < sizeof(uint32_t))
        return -2;

    uint8_t *buf = malloc(size);
    if (!buf || fs_cnt_read(dir_sid, buf, 0, size)) {
        free(buf);
        return -2;
    }

    uint32_t count;
    mem_copy(&count, buf, sizeof(uint32_t));

    if (count == 0 || size < sizeof(uint32_t) + count * sizeof(uint32_t) * 2) {
        free(buf);
        return -1;
    }

    uint32_t index = count;
    for (uint32_t i = 0; i < count; i++) {
        sid_t stored_sid;
        mem_copy(&stored_sid, buf + sizeof(uint32_t) + i * sizeof(uint32_t) * 2, sizeof(sid_t));

        if (SID_IS_SAME(stored_sid, element_sid) ||
                SID_IS_SAME(SID_RESTORE_DISK(stored_sid, dir_sid), element_sid)) {
            index = i;
            break;
        }
    }

    if (index == count) {
        free(buf);
        return -1;
    }

    uint32_t old_table_size = sizeof(uint32_t) + count * sizeof(uint32_t) * 2;
    uint32_t names_size = size - old_table_size;
    uint32_t removed_name_offset;
    mem_copy(&removed_name_offset,
            buf + sizeof(uint32_t) + index * sizeof(uint32_t) * 2 + sizeof(uint32_t),
            sizeof(uint32_t));

    if (removed_name_offset >= names_size) {
        free(buf);
        return -1;
    }

    uint32_t removed_name_length = 0;
    while (removed_name_offset + removed_name_length < names_size &&
            buf[old_table_size + removed_name_offset + removed_name_length] != '\0')
        removed_name_length++;

    if (removed_name_offset + removed_name_length >= names_size) {
        free(buf);
        return -1;
    }
    removed_name_length++;

    uint32_t new_count = count - 1;
    uint32_t new_table_size = sizeof(uint32_t) + new_count * sizeof(uint32_t) * 2;
    uint32_t new_size = new_table_size + names_size - removed_name_length;
    uint8_t *new_buf = calloc(new_size);
    if (!new_buf) {
        free(buf);
        return -2;
    }

    mem_copy(new_buf, &new_count, sizeof(uint32_t));

    for (uint32_t i = 0, j = 0; i < count; i++) {
        if (i == index)
            continue;

        sid_t stored_sid;
        uint32_t name_offset;
        mem_copy(&stored_sid, buf + sizeof(uint32_t) + i * sizeof(uint32_t) * 2, sizeof(sid_t));
        mem_copy(&name_offset,
                buf + sizeof(uint32_t) + i * sizeof(uint32_t) * 2 + sizeof(uint32_t),
                sizeof(uint32_t));

        if (name_offset >= names_size ||
                name_offset == removed_name_offset ||
                (name_offset > removed_name_offset &&
                 name_offset - removed_name_offset < removed_name_length)) {
            free(new_buf);
            free(buf);
            return -1;
        }
        if (name_offset > removed_name_offset)
            name_offset -= removed_name_length;

        uint32_t entry_offset = sizeof(uint32_t) + j * sizeof(uint32_t) * 2;
        mem_copy(new_buf + entry_offset, &stored_sid, sizeof(sid_t));
        mem_copy(new_buf + entry_offset + sizeof(uint32_t), &name_offset, sizeof(uint32_t));
        j++;
    }

    mem_copy(new_buf + new_table_size, buf + old_table_size, removed_name_offset);
    mem_copy(new_buf + new_table_size + removed_name_offset,
            buf + old_table_size + removed_name_offset + removed_name_length,
            names_size - removed_name_offset - removed_name_length);

    if (fs_cnt_set_size(dir_sid, new_size) || fs_cnt_write(dir_sid, new_buf, 0, new_size)) {
        free(new_buf);
        free(buf);
        return -2;
    }

    free(new_buf);
    free(buf);
    return 0;
}

/********************************************
 *                                         *
 *        Standard file operations         *
 *                                         *
********************************************/

int fu_file_set_size(sid_t file_sid, uint32_t size) {
    if (!kfu_is_file(file_sid))
        return -1;

    if (fs_cnt_set_size(file_sid, size))
        return -2;

    return 0;
}

uint32_t fu_file_get_size(sid_t file_sid) {
    if (!kfu_is_file(file_sid))
        return UINT32_MAX;

    return fs_cnt_get_size(file_sid);
}

int fu_file_read(sid_t file_sid, void *buf, uint32_t offset, uint32_t size) {
    return (!kfu_is_file(file_sid) || fs_cnt_read(file_sid, buf, offset, size));
}

int fu_file_write(sid_t file_sid, void *buf, uint32_t offset, uint32_t size) {
    return (!kfu_is_file(file_sid) || fs_cnt_write(file_sid, buf, offset, size));
}

void *__module_func_array[] = {
    (void *) 0xF3A3C4D4, // magic
    kfu_is_dir,
    fu_dir_get_size,
    kfu_dir_get_elm,
    fu_dir_get_content,
    kfu_dir_add,
    fu_remove_from_dir,
    kfu_dir_create,
    kfu_is_file,
    fu_file_set_size,
    fu_file_get_size,
    kfu_file_create,
    fu_file_read,
    fu_file_write,
    kfu_is_afft,
    kfu_afft_create,
    kfu_afft_get_id,
    kfu_path_to_sid,
    fs_format_disk,
    interdisk_register_disk,
};
