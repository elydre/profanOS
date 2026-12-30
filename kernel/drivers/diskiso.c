/*****************************************************************************\
|   === diskiso.c : 2024 ===                                                  |
|                                                                             |
|    Kernel Disk ISO (grub module) reading functions               .pi0iq.    |
|                                                                 d"  . `'b   |
|    This file is part of profanOS and is released under          q. /|\  "   |
|    the terms of the GNU General Public License                   `// \\     |
|                                                                  //   \\    |
|   === elydre : https://github.com/elydre/profanOS ===         #######  \\   |
\*****************************************************************************/

#include <kernel/snowflake.h>
#include <kernel/multiboot.h>
#include <minilib.h>
#include <system.h>

void *diskiso_start;
uint32_t diskiso_size;

int diskiso_init(void) {
    uint32_t start;

    diskiso_size = 0;

    if (g_mboot->mods_count < 1) {
        return 1;
    }

    start = *(uint32_t *) g_mboot->mods_addr;
    diskiso_size = (*(uint32_t *) (g_mboot->mods_addr + sizeof(uint32_t)) - start);

    diskiso_start = (void *) (MEM_BASE_ADDR + PARTS_COUNT * sizeof(allocated_part_t) + 1);

    // copy the module to the new position
    mem_move(diskiso_start, (void *) start, diskiso_size);

    // align the size to the next multiple of VDISK_STEPS
    diskiso_size = (diskiso_size + VDISK_STEPS - 1) & ~(VDISK_STEPS - 1);

    return 0;
}

uint32_t diskiso_get_size(void) {
    return diskiso_size;
}

void *diskiso_get_start(void) {
    return diskiso_start;
}

void diskiso_fini(void) {
    diskiso_size = 0;
}
