/*****************************************************************************\
|   === sector.c : 2025 ===                                                   |
|                                                                             |
|    Part of the filesystem creation tool                          .pi0iq.    |
|                                                                 d"  . `'b   |
|    This file is part of profanOS and is released under          q. /|\  "   |
|    the terms of the GNU General Public License                   `// \\     |
|                                                                  //   \\    |
|   === elydre : https://github.com/elydre/profanOS ===         #######  \\   |
\*****************************************************************************/

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include "butterfly.h"

#define FS_MAGIC 0x34765346

static int next_free_sector = 1;

int fs_sector_get_unused(int disk, int count, sid_t *ret) {
    *ret = SID_FORMAT(disk, next_free_sector);
    next_free_sector += count;
    return count;
}

int fs_sector_note_free(sid_t sid) {
    (void) sid;

    printf("not implemented yet\n");
    return 0;
}

static void bitmap_set(uint32_t sector_count, uint32_t bitmap_sector,
        uint32_t sector) {
    uint32_t byte = sector / 8;
    uint32_t bitmap_sectors = (sector_count + 4095) / 4096;

    if (sector >= sector_count || byte >= bitmap_sectors * SECTOR_SIZE)
        return;

    uint8_t sector_data[SECTOR_SIZE];
    if (vdisk_read(sector_data, SECTOR_SIZE,
            (bitmap_sector + byte / SECTOR_SIZE) * SECTOR_SIZE))
        memset(sector_data, 0, SECTOR_SIZE);

    sector_data[byte % SECTOR_SIZE] |= 1 << (sector % 8);

    vdisk_write(sector_data, SECTOR_SIZE,
        (bitmap_sector + byte / SECTOR_SIZE) * SECTOR_SIZE);
}

int fs_disk_format(void) {
    uint32_t sector_count = vdisk_size() / SECTOR_SIZE;
    uint32_t bitmap_sectors = (sector_count + 4095) / 4096;
    uint32_t bitmap_sector = sector_count - bitmap_sectors;
    uint32_t header[SECTOR_SIZE / sizeof(uint32_t)];
    uint8_t bitmap[SECTOR_SIZE];

    if (sector_count == 0)
        return 1;

    memset(header, 0, SECTOR_SIZE);
    header[0] = FS_MAGIC;
    header[1] = bitmap_sector;
    header[2] = sector_count;

    if (vdisk_write(header, SECTOR_SIZE, 0))
        return 1;

    memset(bitmap, 0, SECTOR_SIZE);
    for (uint32_t i = 0; i < bitmap_sectors; i++) {
        if (vdisk_write(bitmap, SECTOR_SIZE,
                (bitmap_sector + i) * SECTOR_SIZE))
            return 1;
    }

    bitmap_set(sector_count, bitmap_sector, 0);
    for (uint32_t i = 0; i < (uint32_t) next_free_sector; i++)
        bitmap_set(sector_count, bitmap_sector, i);
    for (uint32_t i = 0; i < bitmap_sectors; i++)
        bitmap_set(sector_count, bitmap_sector, bitmap_sector + i);

    return 0;
}
