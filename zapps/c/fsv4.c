/*****************************************************************************\
|   === fsv4.c : 2026 ===                                                     |
|                                                                             |
|    -                                                             .pi0iq.    |
|                                                                 d"  . `'b   |
|    This file is part of profanOS and is released under          q. /|\  "   |
|    the terms of the GNU General Public License                   `// \\     |
|                                                                  //   \\    |
|   === elydre : https://github.com/elydre/profanOS ===         #######  \\   |
\*****************************************************************************/

#include <modules/filesys.h>
#include <profan.h>
#include <string.h>
#include <stdio.h>

int cmd_mount(char *disk, char *mount_point, char *name) {
    sid_t afft_sid = profan_path_resolve(disk);
    if (!fu_is_afft(afft_sid)) {
        fprintf(stderr, "fsv4 mount: error: %s is not a afft\n"); // todo check if is a read disk
        return 1;
    }

    sid_t mount_sid = profan_path_resolve(mount_point);
    if (!fu_is_dir(mount_sid)) {
        fprintf(stderr, "fsv4 mount: error: %s is not a directory\n");
        return 1;
    }

    int disk_id = fu_register_disk(-1, fu_afft_get_id(afft_sid));
    printf("disk_id: %d\n", disk_id);

    if (disk_id < 0) {
        fprintf(stderr, "fsv4 mount: error: failed to register disk for afft %s\n", disk);
        return 1;
    }

    if (fu_dir_add(mount_sid, SID_FORMAT(disk_id, 1), name)) {
        fprintf(stderr, "fsv4 mount: error: failed to mount afft %s at %s\n", disk, mount_point);
        return 1;
    }

    return 0;
}

int cmd_format(char *disk) {
    sid_t disk_sid = profan_path_resolve(disk);
    if (!fu_is_afft(disk_sid)) {
        fprintf(stderr, "fsv4 format: error: %s is not a afft\n");
        return 1;
    }

    int disk_id = fu_register_disk(-1, fu_afft_get_id(disk_sid));
    printf("disk_id: %d\n", disk_id);

    if (disk_id < 0) {
        fprintf(stderr, "fsv4 format: error: failed to register disk for afft %s\n", disk);
        return 1;
    }

    if (fu_format_disk(disk_id, 0)) {
        fprintf(stderr, "fsv4 format: error: failed to format disk %s\n", disk);
        return 1;
    }

    if (SID_IS_NULL(fu_dir_create(SID_FORMAT(disk_id, 1), NULL))) {
        fprintf(stderr, "fsv4 format: error: failed to create root directory on disk %s\n", disk);
        return 1;
    }

    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2 || strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
        puts("Usage: fsv4 <command> ...\n"
            "Commands:\n"
            "  fsv4 mount <disk> <path> <name>\n"
            "  fsv4 format <disk>"
        );
        return 0;
    }

    if (argc == 5 && strcmp(argv[1], "mount") == 0)
        return cmd_mount(argv[2], argv[3], argv[4]);

    if (argc == 3 && strcmp(argv[1], "format") == 0)
        return cmd_format(argv[2]);

    fputs("Usage: fsv4 <command> ...\nTry 'fsv4 -h' for more information.\n", stderr);
    return 1;
}
