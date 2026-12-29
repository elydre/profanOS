/*****************************************************************************\
|   === sector.c : 2026 ===                                                   |
|                                                                             |
|    Filesystem v4 sector management functions                     .pi0iq.    |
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

#define FS_MAGIC         0x34765346
#define FS_HEADER_SECTOR 0
#define FS_BITMAP_SECTOR 1
#define FS_SECTOR_COUNT  2

static int fs_read_header(int disk, uint32_t *header) {
    return interdisk_read(SID_FORMAT(disk, FS_HEADER_SECTOR), header, SECTOR_SIZE);
}

static int fs_bitmap_set(int disk, uint32_t bitmap_sector,
        uint32_t sector, uint32_t sector_count, int used) {
    uint32_t byte = sector / 8;
    uint32_t bitmap_sectors = (sector_count + 4095) / 4096;
    uint8_t buffer[SECTOR_SIZE];

    if (sector >= sector_count || byte >= bitmap_sectors * SECTOR_SIZE)
        return 1;

    sid_t sid = SID_FORMAT(disk, bitmap_sector + byte / SECTOR_SIZE);
    if (interdisk_read(sid, buffer, SECTOR_SIZE))
        return 1;

    if (used)
        buffer[byte % SECTOR_SIZE] |= 1 << (sector % 8);
    else
        buffer[byte % SECTOR_SIZE] &= ~(1 << (sector % 8));

    return interdisk_write(sid, buffer, SECTOR_SIZE);
}

static int fs_sector_find_unused(int disk, uint32_t count, sid_t *ret) {
    uint32_t header[SECTOR_SIZE / sizeof(uint32_t)];

    if (disk < 0 || disk >= SID_MAX_DISK || count == 0)
        return 0;

    if (fs_read_header(disk, header))
        return 0;

    if (header[0] != FS_MAGIC)
        return 0;

    uint32_t bitmap_sector = header[FS_BITMAP_SECTOR];
    uint32_t sector_count = header[FS_SECTOR_COUNT];
    if (bitmap_sector >= sector_count || bitmap_sector == 0)
        return 0;

    uint8_t buffer[SECTOR_SIZE];

    uint32_t found_count = 0;
    uint32_t start_sector;

    for (uint32_t sector = bitmap_sector; sector < sector_count; sector++) {
        if (interdisk_read(SID_FORMAT(disk, sector), buffer, SECTOR_SIZE))
            return 0;

        uint32_t bitmap_byte = (sector - bitmap_sector) * SECTOR_SIZE;

        for (uint32_t byte = 0; byte < SECTOR_SIZE; byte++) {
            for (uint32_t bit = 0; bit < 8; bit++) {
                uint32_t current_sector = (bitmap_byte + byte) * 8 + bit;
                if (current_sector >= sector_count)
                    return 0;

                if ((buffer[byte] >> bit) & 1) {
                    found_count = 0;
                    continue;
                }

                if (found_count == 0)
                    start_sector = current_sector;

                found_count++;
                if (found_count != count)
                    continue;

                for (uint32_t i = 0; i < count; i++) {
                    if (fs_bitmap_set(disk, bitmap_sector, start_sector + i, sector_count, 1))
                        return 0;
                }

                *ret = SID_FORMAT(disk, start_sector);
                return count;
            }
        }
    }

    return 0;
}

int fs_sector_get_unused(int disk, uint32_t count, sid_t *ret) {
    uint32_t disk_size;
    uint32_t required_size;

    if (fs_sector_find_unused(disk, count, ret))
        return count;

    if (interdisk_get_size(disk, &disk_size))
        return 0;

    if (count > (uint32_t) -1 / SECTOR_SIZE ||
            DISK_EXTEND_SIZE > (uint32_t) -1 - disk_size ||
            count * SECTOR_SIZE > (uint32_t) -1 -
                disk_size - DISK_EXTEND_SIZE)
        return 0;

    required_size = disk_size + DISK_EXTEND_SIZE + count * SECTOR_SIZE;
    if (interdisk_set_size(disk, required_size))
        return 0;

    if (fs_sector_apply_size(disk, required_size))
        return 0;

    if (fs_sector_find_unused(disk, count, ret))
        return count;

    return 0;
}

int fs_sector_note_free(sid_t sid, uint32_t count) {
    uint32_t header[SECTOR_SIZE / sizeof(uint32_t)];
    uint32_t disk = SID_DISK(sid);
    uint32_t start = SID_SECTOR(sid);

    if (disk >= SID_MAX_DISK || count == 0)
        return 1;

    if (fs_read_header(disk, header) || header[0] != FS_MAGIC)
        return 1;

    uint32_t bitmap_sector = header[FS_BITMAP_SECTOR];
    uint32_t sector_count = header[FS_SECTOR_COUNT];
    if (start == 0 || start + count > bitmap_sector)
        return 1;

    for (uint32_t i = 0; i < count; i++) {
        if (fs_bitmap_set(disk, bitmap_sector, start + i, sector_count, 0))
            return 1;
    }

    return 0;
}

int fs_sector_apply_size(int disk, uint32_t size) {
    uint32_t header[SECTOR_SIZE / sizeof(uint32_t)];
    uint32_t old_sector_count;
    uint32_t old_bitmap_sectors;
    uint32_t old_bitmap_sector;
    uint32_t new_sector_count;
    uint32_t new_bitmap_sectors;
    uint32_t new_bitmap_sector;
    uint8_t *old_bitmap;
    uint8_t *new_bitmap;

    if (disk < 0 || disk >= SID_MAX_DISK)
        return 1;

    if (fs_read_header(disk, header) || header[0] != FS_MAGIC)
        return 1;

    old_sector_count = header[FS_SECTOR_COUNT];
    old_bitmap_sector = header[FS_BITMAP_SECTOR];
    if (old_bitmap_sector == 0 || old_bitmap_sector >= old_sector_count)
        return 1;

    old_bitmap_sectors = (old_sector_count + 4095) / 4096;
    old_bitmap = malloc(old_bitmap_sectors * SECTOR_SIZE);
    if (old_bitmap == NULL)
        return 1;

    for (uint32_t i = 0; i < old_bitmap_sectors; i++) {
        if (interdisk_read(SID_FORMAT(disk, old_bitmap_sector + i),
                old_bitmap + i * SECTOR_SIZE, SECTOR_SIZE)) {
            free(old_bitmap);
            return 1;
        }
    }

    if (interdisk_set_size(disk, size))
        goto error;

    new_sector_count = size / SECTOR_SIZE;
    new_bitmap_sectors = (new_sector_count + 4095) / 4096;
    if (new_sector_count <= new_bitmap_sectors + 1)
        goto error;

    new_bitmap_sector = new_sector_count - new_bitmap_sectors;
    new_bitmap = malloc(new_bitmap_sectors * SECTOR_SIZE);
    if (new_bitmap == NULL)
        goto error;

    mem_set(new_bitmap, 0, new_bitmap_sectors * SECTOR_SIZE);

    for (uint32_t sector = 0;
            sector < new_sector_count && sector < old_sector_count;
            sector++) {
        if (sector >= new_bitmap_sector)
            break;
        if (sector == 0 || sector >= old_bitmap_sector)
            continue;

        uint32_t byte = sector / 8;
        uint32_t old_byte_sector = byte / SECTOR_SIZE;
        if ((old_bitmap[old_byte_sector * SECTOR_SIZE + byte % SECTOR_SIZE] >>
                (sector % 8)) & 1) {
            uint32_t new_byte = sector / 8;
            new_bitmap[new_byte / SECTOR_SIZE * SECTOR_SIZE +
                    new_byte % SECTOR_SIZE] |= 1 << (sector % 8);
        }
    }

    uint32_t header_byte = 0;
    new_bitmap[header_byte / SECTOR_SIZE * SECTOR_SIZE +
            header_byte % SECTOR_SIZE] |= 1;

    for (uint32_t i = 0; i < new_bitmap_sectors; i++) {
        uint32_t sector = new_bitmap_sector + i;
        uint32_t byte = sector / 8;
        new_bitmap[byte / SECTOR_SIZE * SECTOR_SIZE +
                byte % SECTOR_SIZE] |= 1 << (sector % 8);
    }

    for (uint32_t i = 0; i < new_bitmap_sectors; i++) {
        if (interdisk_write(SID_FORMAT(disk, new_bitmap_sector + i),
                new_bitmap + i * SECTOR_SIZE, SECTOR_SIZE))
            goto bitmap_error;
    }

    mem_set(header, 0, SECTOR_SIZE);
    header[0] = FS_MAGIC;
    header[FS_BITMAP_SECTOR] = new_bitmap_sector;
    header[FS_SECTOR_COUNT] = new_sector_count;
    if (interdisk_write(SID_FORMAT(disk, FS_HEADER_SECTOR), header, SECTOR_SIZE)) {
        free(new_bitmap);
        free(old_bitmap);
        return 1;
    }

    free(new_bitmap);
    free(old_bitmap);
    return 0;

bitmap_error:
    free(new_bitmap);
error:
    free(old_bitmap);
    return 1;
}

int fs_format_disk(int disk, uint32_t max_size) {
    uint32_t size;
    uint32_t sector_count;
    uint32_t bitmap_sectors;
    uint32_t bitmap_sector;
    uint32_t header[SECTOR_SIZE / sizeof(uint32_t)];
    uint8_t bitmap[SECTOR_SIZE];

    if (interdisk_get_size(disk, &size)) {
        kprintf_serial("[fs_format_disk] error line %d\n", __LINE__);
        return 1;
    }

    if (max_size && max_size < size)
        size = max_size;

    sector_count = size / SECTOR_SIZE;

    bitmap_sectors = (sector_count + 4095) / 4096;
    if (sector_count <= bitmap_sectors + 1) {
        kprintf_serial("[fs_format_disk] error line %d\n", __LINE__);
        return 1;
    }

    bitmap_sector = sector_count - bitmap_sectors;

    mem_set(header, 0, SECTOR_SIZE);
    header[0] = FS_MAGIC;
    header[FS_BITMAP_SECTOR] = bitmap_sector;
    header[FS_SECTOR_COUNT] = sector_count;

    if (interdisk_write(SID_FORMAT(disk, FS_HEADER_SECTOR), header, SECTOR_SIZE)) {
        kprintf_serial("[fs_format_disk] error line %d\n", __LINE__);
        return 1;
    }


    mem_set(bitmap, 0, SECTOR_SIZE);
    for (uint32_t i = 0; i < bitmap_sectors; i++) {
        if (interdisk_write(SID_FORMAT(disk, bitmap_sector + i), bitmap, SECTOR_SIZE)) {
            kprintf_serial("[fs_format_disk] error line %d\n", __LINE__);
            return 1;
        }
    }

    if (fs_bitmap_set(disk, bitmap_sector, 0, sector_count, 1)) {
        kprintf_serial("[fs_format_disk] error line %d\n", __LINE__);
        return 1;
    }

    for (uint32_t i = 0; i < bitmap_sectors; i++) {
        if (fs_bitmap_set(disk, bitmap_sector, bitmap_sector + i, sector_count, 1)) {
            kprintf_serial("[fs_format_disk] error line %d\n", __LINE__);
            return 1;
        }
    }

    return 0;
}
