/*****************************************************************************\
|   === filesys.c : 2026 ===                                                  |
|                                                                             |
|    Kernel main filesystem functions                              .pi0iq.    |
|                                                                 d"  . `'b   |
|    This file is part of profanOS and is released under          q. /|\  "   |
|    the terms of the GNU General Public License                   `// \\     |
|                                                                  //   \\    |
|   === elydre : https://github.com/elydre/profanOS ===         #######  \\   |
\*****************************************************************************/

#include <kernel/butterfly.h>
#include <drivers/diskiso.h>
#include <minilib.h>
#include <system.h>

uint32_t sector_data[SECTOR_SIZE / sizeof(uint32_t)];

int filesys_init(void) {
    interdisk_init();
    vdisk_init();

    uint32_t initrd_size = diskiso_get_size();
    int d0_afft;

    if (initrd_size) {
        int d0_afft = vdisk_create(diskiso_get_start(), initrd_size);

        if (d0_afft < 0 || interdisk_register_disk(0, d0_afft) != 0) {
            sys_error("Failed to create vdisk for initrd");
            return -1;
        }

        diskiso_fini();

        kfu_dir_create(SID_ROOT, "tmp");
        kfu_dir_create(SID_ROOT, "dev");
    } else {
        d0_afft = vdisk_create(calloc(0x100000), 0x100000);

        if (d0_afft < 0 || interdisk_register_disk(0, d0_afft) != 0) {
            sys_error("Failed to create vdisk for filesystem");
            return 1;
        }

        if (vdisk_add_to_dev(d0_afft)) {
            sys_error("Failed to add vdisks to /dev");
            return 1;
        }

        if (fs_format_disk(0, 0)) {
            sys_error("Failed to format vdisk for filesystem");
            return 1;
        }

        kfu_dir_create(SID_ROOT, NULL); // root directory
        kfu_dir_create(SID_ROOT, "tmp");
        kfu_dir_create(SID_ROOT, "dev");
        kfu_dir_create(SID_ROOT, "sys");
    }

    return 0;
}
