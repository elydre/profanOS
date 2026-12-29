/*****************************************************************************\
|   === ctr_size.c : 2026 ===                                                 |
|                                                                             |
|    Kernel container size modification functions                  .pi0iq.    |
|                                                                 d"  . `'b   |
|    This file is part of profanOS and is released under          q. /|\  "   |
|    the terms of the GNU General Public License                   `// \\     |
|                                                                  //   \\    |
|   === elydre : https://github.com/elydre/profanOS ===         #######  \\   |
\*****************************************************************************/

#include <kernel/butterfly.h>
#include <minilib.h>
#include <system.h>


int fs_cnt_shrink_size(sid_t loca_sid, uint32_t to_shrink) {
    uint32_t local_data[SECTOR_SIZE / sizeof(uint32_t)];

    // check if sector is cnt locator

    if (interdisk_read(loca_sid, local_data, SECTOR_SIZE)) {
        sys_error("failed to read d%ds%d", SID_DISK(loca_sid), SID_SECTOR(loca_sid));
        return -1;
    }

    // check if sector linked to another locator
    sid_t *next_sid = &local_data[SECTOR_SIZE / sizeof(uint32_t) - 1];

    if (!SID_IS_NULL(*next_sid)) {
        int ret = fs_cnt_shrink_size(SID_RESTORE_DISK(*next_sid, loca_sid), to_shrink);
        if (ret <= 0) {
            return ret == 0 ? -2 : ret;
        }
        *next_sid = SID_NULL;
        to_shrink = ret;
    }

    // remove core sectors
    for (int i = LINKS_IN_LOCA - 1; i >= 0; i--) {
        if (to_shrink == 0)
            break;

        sid_t    core_sid   = local_data[i * 2];
        uint32_t core_count = local_data[i * 2 + 1];

        if (SID_IS_NULL(core_sid)) {
            continue;
        }

        core_sid = SID_RESTORE_DISK(core_sid, loca_sid);

        for (int j = core_count - 1; j >= 0; j--) {
            if (to_shrink == 0)
                break;

            fs_sector_note_free(core_sid + j, 1);
            core_count -= 1;
            to_shrink -= 1;
        }

        if (core_count == 0)
            local_data[i * 2] = SID_NULL;
        local_data[i * 2 + 1] = core_count;
    }

    // remove locator if empty
    if (to_shrink) {
        fs_sector_note_free(loca_sid, 1);
    } else if (interdisk_write(loca_sid, local_data, SECTOR_SIZE)) {
        sys_error("failed to write d%ds%d", SID_DISK(loca_sid), SID_SECTOR(loca_sid));
        return -1;
    }

    return to_shrink;
}

int fs_cnt_grow_size(uint32_t loca_sid, uint32_t to_grow) {
    uint32_t local_data[SECTOR_SIZE / sizeof(uint32_t)];

    // jump to last locator
    do {
        if (interdisk_read(loca_sid, local_data, SECTOR_SIZE)) {
            sys_fatal("AAA");
            sys_warning("failed to read d%ds%d", SID_DISK(loca_sid), SID_SECTOR(loca_sid));
            return -1;
        }

        uint32_t next_sid = local_data[SECTOR_SIZE / sizeof(uint32_t) - 1];

        if (SID_IS_NULL(next_sid)) {
            break;
        }

        loca_sid = SID_RESTORE_DISK(next_sid, loca_sid);

        kprintf_serial("loca_sid = %x\n", loca_sid);
    } while (1);

    while (to_grow) {
        // find space in locator

        for (int i = 0; i < LINKS_IN_LOCA; i++) {
            sid_t    core_sid   = local_data[i * 2];
            uint32_t core_count = local_data[i * 2 + 1];

            if (SID_IS_NULL(core_sid)) {
                // found space
                int count = fs_sector_get_unused(SID_DISK(loca_sid), to_grow, &core_sid);

                if (count < 1) {
                    sys_warning("no more sectors in d%d", SID_DISK(loca_sid));
                    return -1;
                }

                local_data[i * 2]     = SID_ANONYMIZE(core_sid);
                local_data[i * 2 + 1] = count;
                to_grow -= count;

                if (to_grow == 0)
                    break;
            }

            // TODO check if core can be extended
            UNUSED(core_count);
        }

        if (to_grow) {
            sid_t next_sid;
            uint32_t next_data[SECTOR_SIZE / sizeof(uint32_t)];

            if (fs_sector_get_unused(SID_DISK(loca_sid), 1, &next_sid) != 1) {
                sys_warning("no more sectors in d%d", SID_DISK(loca_sid));
                return -1;
            }

            kprintf_serial("to_grow %x -> %x\n", loca_sid, next_sid);

            mem_set(next_data, 0, SECTOR_SIZE);
            // next_data[SECTOR_SIZE / sizeof(uint32_t) - 1] = SID_NULL;

            if (interdisk_write(next_sid, next_data, SECTOR_SIZE)) {
                fs_sector_note_free(next_sid, 1);
                sys_error("failed to write d%ds%d", SID_DISK(next_sid), SID_SECTOR(next_sid));
                return -1;
            }

            local_data[SECTOR_SIZE / sizeof(uint32_t) - 1] = SID_ANONYMIZE(next_sid);

            if (interdisk_write(loca_sid, local_data, SECTOR_SIZE)) {
                fs_sector_note_free(next_sid, 1);
                sys_error("failed to write d%ds%d", SID_DISK(loca_sid), SID_SECTOR(loca_sid));
                return -1;
            }

            loca_sid = next_sid;
            mem_copy(local_data, next_data, SECTOR_SIZE);
        }
    }

    if (interdisk_write(loca_sid, local_data, SECTOR_SIZE)) {
        sys_error("failed to write d%ds%d", SID_DISK(loca_sid), SID_SECTOR(loca_sid));
        return -1;
    }

    return 0;
}

int fs_cnt_set_size(sid_t sid, uint32_t size) {
    if (interdisk_read(sid, sector_data, SECTOR_SIZE) || sector_data[0] != SF_HEAD) {
        sys_warning("[fs_cnt_set_size] not a cnt header d%ds%d", SID_DISK(sid), SID_SECTOR(sid));
        return 1;
    }

    sid_t loca_sid = sector_data[SECTOR_SIZE / sizeof(uint32_t) - 1];

    if (SID_IS_NULL(loca_sid)) {
        sys_error("cnt has no locator d%ds%d", SID_DISK(sid), SID_SECTOR(sid));
        return 1;
    }

    loca_sid = SID_RESTORE_DISK(loca_sid, sid);

    uint32_t old_count = sector_data[1] / SECTOR_SIZE + (sector_data[1] % SECTOR_SIZE != 0);
    uint32_t new_count = size / SECTOR_SIZE + (size % SECTOR_SIZE != 0);

    if (old_count < new_count) {
        // grow cnt
        if (fs_cnt_grow_size(loca_sid, new_count - old_count)) {
            return 1;
        }
    } else if (old_count > new_count) {
        // shrink cnt
        int ret = fs_cnt_shrink_size(loca_sid, old_count - new_count);

        if (ret == -2)  // TODO check if this can be improved
            ret = 0;

        if (ret) {
            sys_error("[cnt_set_size] Could not shrink cnt");
            return 1;
        }
    }

    sector_data[1] = size;

    if (interdisk_write(sid, sector_data, SECTOR_SIZE)) {
        sys_error("failed to write d%ds%d", SID_DISK(sid), SID_SECTOR(sid));
        return 1;
    }

    return 0;
}

uint32_t fs_cnt_get_size(sid_t sid) {
    if (interdisk_read(sid, sector_data, SECTOR_SIZE) || sector_data[0] != SF_HEAD) {
        sys_warning("[fs_cnt_set_size] not a cnt header d%ds%d", SID_DISK(sid), SID_SECTOR(sid));
        return UINT32_MAX;
    }

    return sector_data[1];
}
