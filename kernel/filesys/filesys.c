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

int initrd_to_vdisk(void) {
    uint8_t *initrd = diskiso_get_start();
    uint32_t initrd_size = diskiso_get_size();

    if (initrd_size == 0) {
        sys_error("Initrd is empty or missing");
        return -1;
    }

    int afft = vdisk_create(initrd, initrd_size);

    if (afft < 0 || interdisk_register_disk(1, afft) != 1) {
        sys_error("Failed to create vdisk for initrd");
        return -1;
    }

    diskiso_fini();
    return afft;
}

int filesys_init(void) {
    interdisk_init();
    vdisk_init();

    int d0_afft = vdisk_create(calloc(0x100000), 0x100000);

    if (d0_afft < 0 || interdisk_register_disk(0, d0_afft) != 0) {
        sys_error("Failed to create vdisk for filesystem");
        return 1;
    }

    if (fs_format_disk(0, 0)) {
        sys_error("Failed to format vdisk for filesystem");
        return 1;
    }

    kfu_dir_create(SID_ROOT, NULL); // root directory
    kfu_dir_create(SID_ROOT, "tmp");
    kfu_dir_create(SID_ROOT, "dev");

    int d1_afft = initrd_to_vdisk();

    if (d1_afft < 0)
        return 1;

    if (kfu_dir_add(
        SID_ROOT,
        kfu_path_to_sid(SID_FORMAT(1, 1), "/user"),
        "user"
    ) || kfu_dir_add(
        SID_ROOT,
        kfu_path_to_sid(SID_FORMAT(1, 1), "/bin"),
        "bin"
    ) || kfu_dir_add(
        SID_ROOT,
        kfu_path_to_sid(SID_FORMAT(1, 1), "/lib"),
        "lib"
    ) || kfu_dir_add(
        SID_ROOT,
        kfu_path_to_sid(SID_FORMAT(1, 1), "/sys"),
        "sys"
    ) || kfu_dir_add(
        SID_ROOT,
        kfu_path_to_sid(SID_FORMAT(1, 1), "/zada"),
        "zada"
    )) {
        return 1;
    }

    if (vdisk_add_to_dev(d0_afft) || vdisk_add_to_dev(d1_afft)) {
        sys_error("Failed to add vdisks to /dev");
        return 1;
    }

    uint32_t src_sid = kfu_path_to_sid(SID_FORMAT(1, 1), "/src");

    return (!SID_IS_NULL(src_sid) && kfu_dir_add(
        SID_ROOT,
        src_sid,
        "src"
    ));
}
