/*****************************************************************************\
|   === vdisk.c : 2026 ===                                                    |
|                                                                             |
|    Kernel virtual disk implementation                            .pi0iq.    |
|                                                                 d"  . `'b   |
|    This file is part of profanOS and is released under          q. /|\  "   |
|    the terms of the GNU General Public License                   `// \\     |
|                                                                  //   \\    |
|   === elydre : https://github.com/elydre/profanOS ===         #######  \\   |
\*****************************************************************************/

#include <kernel/butterfly.h>
#include <kernel/afft.h>
#include <minilib.h>
#include <system.h>

typedef struct {
    uint32_t size;
    uint32_t display_id;
    uint8_t *parts[VDISK_MAX_SIZE / VDISK_STEPS];
} vdisk_t;

vdisk_t *g_vdisks[AFFT_MAX];

// internal functions

static int vdisk_extend(vdisk_t *vdisk, uint32_t newsize) {
    // align the new size to the next multiple of VDISK_STEPS
    newsize = (newsize + VDISK_STEPS - 1) & ~(VDISK_STEPS - 1);

    if (newsize <= vdisk->size)
        return 0;

    if (newsize > VDISK_MAX_SIZE)
        return 1;

    uint32_t to_alloc = newsize - vdisk->size;

    kprintf_serial("[vdisk_extend] extending vdisk %d from %d to %d bytes\n", vdisk->display_id, vdisk->size, newsize);

    void *newdata = malloc(to_alloc);
    if (newdata == NULL)
        return 1;

    for (uint32_t i = 0; i < to_alloc / VDISK_STEPS; i++)
        vdisk->parts[(vdisk->size / VDISK_STEPS) + i] = newdata + i * VDISK_STEPS;

    vdisk->size = newsize;

    return 0;
}

static int vdisk_write(uint32_t afft_id, void *data, uint32_t offset, uint32_t size) {
    if (afft_id >= AFFT_MAX || g_vdisks[afft_id] == NULL) {
        sys_error("vdisk_write: invalid afft_id %d", afft_id);
        return -1;
    }

    vdisk_t *vdisk = g_vdisks[afft_id];

    if (offset + size > vdisk->size)
        return -1;

    // kprintf("\e[90mvdisk_write: afft_id=%d, offset=%d, size=%d\e[0m\n", afft_id, offset, size);

    for (uint32_t i = 0; i < size; i++) {
        uint32_t part_index = (offset + i) / VDISK_STEPS;
        uint32_t part_offset = (offset + i) % VDISK_STEPS;

        if (vdisk->parts[part_index] == 0) {
            sys_error("vdisk_write: unallocated part at index %d", part_index);
            return -1;
        }

        vdisk->parts[part_index][part_offset] = ((uint8_t *) data)[i];
    }

    return 0;
}

static int vdisk_read(uint32_t afft_id, void *buffer, uint32_t offset, uint32_t size) {
    if (afft_id >= AFFT_MAX || g_vdisks[afft_id] == NULL) {
        sys_error("vdisk_read: invalid afft_id %d", afft_id);
        return -1;
    }

    vdisk_t *vdisk = g_vdisks[afft_id];

    if (offset + size > vdisk->size)
        return -1;

    // kprintf_serial("\e[90mvdisk_read: afft_id=%d, offset=%d, size=%d\e[0m\n", afft_id, offset, size);

    for (uint32_t i = 0; i < size; i++) {
        uint32_t part_index = (offset + i) / VDISK_STEPS;
        uint32_t part_offset = (offset + i) % VDISK_STEPS;

        if (vdisk->parts[part_index] == 0) {
            sys_error("vdisk_read: unallocated part at index %d", part_index);
            return -1;
        }

        ((uint8_t *) buffer)[i] = vdisk->parts[part_index][part_offset];
    }

    return 0;
}

static int vdisk_cmd(uint32_t afft_id, uint32_t cmd, void *arg) {
    afft_id &= 0x0000FFFF;

    if (afft_id >= AFFT_MAX || g_vdisks[afft_id] == NULL)
        return -1;

    switch (cmd) {
        case AFFTC_DISK_GETSIZE:
            *(uint32_t *) arg = g_vdisks[afft_id]->size;
            return 0;
        case AFFTC_DISK_SETSIZE:
            if (vdisk_extend(g_vdisks[afft_id], *(uint32_t *) arg))
                return -1;
            return 0;
    }

    return -1;
}

static void format_name(char name[16], uint32_t id) {
    str_copy(name, "vdisk");
    int2str(id, name + 5);
}

// public functions

int vdisk_add_to_dev(uint32_t afft_id) {
    char display_name[16];

    if (afft_id >= AFFT_MAX || g_vdisks[afft_id] == NULL)
        return 1;

    format_name(display_name, g_vdisks[afft_id]->display_id);

    return SID_IS_NULL(kfu_afft_create("/dev", display_name, afft_id));
}

int vdisk_create(void *mem, uint32_t size) { // returns a afft id
    static uint32_t vdisk_counter = 0;

    if (size % VDISK_STEPS != 0 || size > VDISK_MAX_SIZE) {
        sys_warning("vdisk_create: invalid size %d, must be multiple of %d and <= %d", size, VDISK_STEPS, VDISK_MAX_SIZE);
        return -1;
    }

    char display_name[16];
    format_name(display_name, vdisk_counter);

    int afft_id = afft_register(
        AFFT_AUTO,
        vdisk_read,
        vdisk_write,
        vdisk_cmd,
        display_name
    );

    if (afft_id < 0)
        return -1;

    vdisk_t *vdisk = malloc(sizeof(vdisk_t));
    vdisk->display_id = vdisk_counter++;

    for (uint32_t i = 0; i < VDISK_MAX_SIZE / VDISK_STEPS; i++)
        vdisk->parts[i] = NULL;

    if (mem != NULL) {
        for (uint32_t i = 0; i < size / VDISK_STEPS; i++)
            vdisk->parts[i] = mem + i * VDISK_STEPS;
        vdisk->size = size;
    } else {
        vdisk->size = 0;
    }

    g_vdisks[afft_id] = vdisk;
    return afft_id;
}

void vdisk_destroy(uint32_t afft_id) {
    if (afft_id >= AFFT_MAX || g_vdisks[afft_id] == NULL)
        return;

    vdisk_t *disk = g_vdisks[afft_id];

    // remove the entry from filesystem
    char path[21];
    str_copy(path, "/dev/");
    format_name(path + 5, disk->display_id);

    sid_t sid = kfu_path_to_sid(SID_ROOT, path);
    if (!SID_IS_NULL(sid))
        fs_cnt_delete(sid);

    afft_unregister(afft_id);

    for (uint32_t i = 0; i < disk->size / VDISK_STEPS; i++) {
        if (disk->parts[i] != NULL)
            free(disk->parts[i]);
    }

    free(disk);
}

int vdisk_init(void) {
    for (int i = 0; i < AFFT_MAX; i++)
        g_vdisks[i] = NULL;
    return 0;
}
