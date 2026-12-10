#~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~#
#   === maketool.py : 2024 ===                                                #
#                                                                             #
#    Python script to build profanOS images                        .pi0iq.    #
#                                                                 d"  . `'b   #
#    This file is part of profanOS and is released under          q. /|\  "   #
#    the terms of the GNU General Public License                   `// \\     #
#                                                                  //   \\    #
#   === elydre : https://github.com/elydre/profanOS ===         #######  \\   #
#~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~#

import datetime
import os
import sys
import threading
from time import sleep

# SETTINGS
SHOW_CMD    = False     # show full command line     [0]
COMPCT_LINE = True      # cut line if too long       [1]
LOG_FILE    = True      # write build logs file      [1]
DEBUG_MKFS  = True      # run mkfsv4 with valgrind   [0]
USE_THREADS = True      # multi-thread compiling     [1]

# SETUP
TOOLS_DIR = "tools"
OUT_DIR   = "out"

HDD_MAP = {
    "bin": f"{OUT_DIR}/zapps",
    "lib": f"{OUT_DIR}/zlibs",
    "sys": f"{OUT_DIR}/sys",
    "user": "sys_dir/user",
    "zada": [
        "sys_dir/zada",
        f"{OUT_DIR}/zada",
    ],
}

CC   = "gcc"
LD   = "ld"
SHRD = "gcc -shared -m32 -nostdlib"

KERNEL_SRC = [f"kernel/{e}" for e in os.listdir("kernel")] + ["boot"]
KERNEL_HEADERS = ["include/kernel"]

ZHEADERS = ["include/zlibs", "include/addons"]

ZAPPS_DIR = "zapps"
ZLIBS_DIR = "zlibs"
ZAPPS_BIN = "x"         # zapps/x
ZLIBS_MOD = "modules"   # zlibs/modules
ZLIBS_STT = "static"    # zlibs/static

LINK_FILENAME = "_link.txt" # multi file link
INCLUDE_DIR   = "include"   # multi file include

LINK_LINE_MAX = 12          # max line for link instructions

CFLAGS     = "-m32 -march=i686 -ffreestanding -fno-exceptions -fno-stack-protector -nostdinc -nostdlib -Wundef "
CFLAGS    += "-Wall -Wextra -D__profanOS__"

CC_OPTIM   = "-fno-omit-frame-pointer -O" # level defined in env PROFANOS_OPTIM

KERN_FLAGS = f"{CFLAGS} -fno-pie -I include/kernel"
ZAPP_FLAGS = f"{CFLAGS} -Werror"
ZLIB_FLAGS = f"{CFLAGS} -Wno-unused -Werror -fPIC"
STT_FLAGS  = f"{CFLAGS} -Wno-unused -Werror -fPIC"
MOD_FLAGS  = f"{CFLAGS} -Wno-unused -Werror -fPIC -I include/kernel -D_KERNEL_MODULE"

KERN_LINK  = f"-m elf_i386 -T {TOOLS_DIR}/link_kernel.ld -Map {OUT_DIR}/make/ldkernel.map"
LD_FLAGS   = "-m elf_i386 -nostdlib"

QEMU_SPL   = "qemu-system-i386 -device ahci,id=ahci -drive file=disk.img,id=disk,if=none,format=raw -device ide-hd,drive=disk,bus=ahci.0"
QEMU_KVM   = "qemu-system-i386 -enable-kvm -m 256M"

QEMU_FLAGS = "-serial stdio"
QEMU_AUDIO = "-m 256M -device intel-hda -device hda-duplex"
QEMU_NETDG = "-netdev user,id=u1 -device e1000,netdev=u1 -object filter-dump,id=f1,netdev=u1,file=dump.dat"

COLOR_INFO = (120, 250, 161)
COLOR_EXEC = (170, 170, 170)
COLOR_EROR = (255, 100, 80)

def cprint(color, text, end="\n"):
    r, g, b = color
    print(f"\033[38;2;{r};{g};{b}m{text}\033[0m", end=end)

opti_level = os.getenv("PROFANOS_OPTIM")

if opti_level is not None:
    if opti_level not in ["0", "1", "2", "3", "s", "g"]:
        cprint(COLOR_EROR, f"unknown optimization level '{opti_level}'")
        os._exit(1)
    cprint(COLOR_INFO, f"use -O{opti_level} for compilation")
    ZAPP_FLAGS += f" {CC_OPTIM}{opti_level}"

if os.getenv("PROFANOS_KIND") == "1":
    cprint(COLOR_INFO, "profanOS kind mode enabled")
    ZAPP_FLAGS = ZAPP_FLAGS.replace("-Wall", "").replace("-Wextra", "").replace("-Werror", "").replace("-Wundef", "")
for e in ZHEADERS:
    if os.path.exists(e):
        ZAPP_FLAGS += f" -I {e}"
        ZLIB_FLAGS += f" -I {e}"
        STT_FLAGS  += f" -I {e}"
        MOD_FLAGS  += f" -I {e}"

last_modif    = lambda path: os.stat(path).st_mtime
file_exists   = lambda path: os.path.exists(path) and os.path.isfile(path)
files_in_dir  = lambda directory, extension: [file for file in os.listdir(directory) if file.endswith(extension)]
out_file_name = lambda file_path, sub_dir: f"{OUT_DIR}/{sub_dir}/{file_path.split('/')[-1].split('.')[0]}.o"
remove_ext    = lambda name: ''.join(name.split('.')[:-1])
file1_newer   = lambda file1, file2: last_modif(file1) > last_modif(file2) if (
                                   file_exists(file1) and file_exists(file2)) else False

def files_in_dir_rec(directory, extention):
    liste = []

    for file in os.listdir(directory):
        if not os.path.isfile(f"{directory}/{file}"):
            liste.extend(files_in_dir_rec(f"{directory}/{file}", extention))

        elif file.endswith(extention):
            liste.append(f"{directory}/{file}")

    return liste

def threadable_call(function, args):
    if USE_THREADS:
        threading.Thread(target=function, args=args).start()
    else:
        function(*args)

def print_and_exec(command):
    try:
        shell_len = os.get_terminal_size().columns
    except Exception:
        shell_len = 180

    if SHOW_CMD:
        if COMPCT_LINE and len(command) > shell_len:
            cprint(COLOR_EXEC, f"{command[:shell_len - 3]}...")
        else: cprint(COLOR_EXEC, command)

    code = os.system(command) >> 8

    if code != 0:
        cprint(COLOR_EROR, f"command '{command}' failed with code {code}")
        os._exit(code)

def print_info_line(text):
    if SHOW_CMD:
        return

    try:
        shell_len = os.get_terminal_size().columns
    except Exception:
        shell_len = 180

    if COMPCT_LINE and len(text) > shell_len:
        cprint(COLOR_EXEC, f"{text[:shell_len - 3]}...")
    else: cprint(COLOR_EXEC, text)

def gen_need_dict():
    need, out = {"c":[], "h": [], "asm":[]}, []

    for dir in KERNEL_SRC:
        try:
            need["c"].extend([f"{dir}/{file}" for file in files_in_dir(dir, ".c")])
            need["asm"].extend([f"{dir}/{file}" for file in files_in_dir(dir, ".asm")])
            out.extend([out_file_name(file, "kernel") for file in files_in_dir(dir, ".c")])
            out.extend([out_file_name(file, "kernel") for file in files_in_dir(dir, ".asm")])
        except FileNotFoundError:
            cprint(COLOR_EROR, f"{dir} directory not found")

    for dir in KERNEL_HEADERS:
        for fulldir in [dir] + [f"{dir}/{subdir}" for subdir in os.listdir(dir) if os.path.isdir(f"{dir}/{subdir}")]:
            try: need["h"].extend([f"{fulldir}/{file}" for file in files_in_dir(fulldir, ".h")])
            except FileNotFoundError: cprint(COLOR_EROR, f"{fulldir} directory not found")

    for file in need["h"]:
        if file1_newer(file, "kernel.elf"):
            cprint(COLOR_INFO, f"header '{file}' was modified, need to rebuild all")
            del need["h"]
            return need, out

    del need["h"]

    for file in [file for file in need["asm"] if file1_newer(out_file_name(file, "kernel"), file)]:
        need["asm"].remove(file)

    for file in [file for file in need["c"] if file1_newer(out_file_name(file, "kernel"), file)]:
        need["c"].remove(file)

    return need, out


def elf_image():
    need, out = gen_need_dict()

    if not os.path.exists(f"{OUT_DIR}/kernel"):
        cprint(COLOR_INFO, f"creating '{OUT_DIR}/kernel' directory")
        os.makedirs(f"{OUT_DIR}/kernel")

    if len(need['c']): cprint(COLOR_INFO, f"{len(need['c'])} files to compile")

    def f_temp(file, type):
        global total

        print_info_line(file)

        if type == "c":
            print_and_exec(f"{CC} -c {file} -o {out_file_name(file, 'kernel')} {KERN_FLAGS}")
        elif type == "asm":
            print_and_exec(f"nasm -f elf32 {file} -o {out_file_name(file, 'kernel')}")
        else:
            cprint(COLOR_EROR, f"unknown file type '{type}'")
        total -= 1

    global total
    total = len(need["c"]) + len(need["asm"])

    for file in need["c"]:
        threadable_call(f_temp, (file, "c"))

    for file in need["asm"]:
        threadable_call(f_temp, (file, "asm"))

    while total: pass # on a besoin d'attendre que tout soit fini

    if not os.path.exists(f"{OUT_DIR}/make"):
        cprint(COLOR_INFO, f"creating '{OUT_DIR}/make' directory")
        os.makedirs(f"{OUT_DIR}/make")

    if need["c"] or need["asm"]:
        in_files = " ".join(out)
        print_info_line("linking kernel.elf")
        print_and_exec(f"{LD} {KERN_LINK} {in_files} -o kernel.elf")


def build_disk_elfs():
    if not os.path.exists(f"{OUT_DIR}/zapps"):
        cprint(COLOR_EXEC, f"[mkdir] {OUT_DIR}/zapps")
        os.makedirs(f"{OUT_DIR}/zapps")

    if not os.path.exists(f"{OUT_DIR}/zlibs"):
        cprint(COLOR_EXEC, f"[mkdir] {OUT_DIR}/zlibs")
        os.makedirs(f"{OUT_DIR}/zlibs")

    if not os.path.exists(f"{OUT_DIR}/make"):
        cprint(COLOR_EXEC, f"[mkdir] {OUT_DIR}/make")
        os.makedirs(f"{OUT_DIR}/make")

    if not file_exists(f"{OUT_DIR}/make/entry_bin.o") or file1_newer(
                "{TOOLS_DIR}/entry_bin.c", f"{OUT_DIR}/make/entry_bin.o"):
        cprint(COLOR_EXEC, f"{TOOLS_DIR}/entry_bin.c")
        print_and_exec(f"{CC} -c {TOOLS_DIR}/entry_bin.c -o {OUT_DIR}/make/entry_bin.o {ZAPP_FLAGS}")

    if not file_exists(f"{OUT_DIR}/make/entry_elf.o") or file1_newer(
                "{TOOLS_DIR}/entry_elf.c", f"{OUT_DIR}/make/entry_elf.o"):
        cprint(COLOR_EXEC, f"{TOOLS_DIR}/entry_elf.c")
        print_and_exec(f"{CC} -c {TOOLS_DIR}/entry_elf.c -o {OUT_DIR}/make/entry_elf.o {ZAPP_FLAGS}")

    def get_required_libs(name, liblist):
        required_libs = []
        with open(name, "r") as f:
            for _ in range(LINK_LINE_MAX):
                first_line = f.readline()
                if not first_line.startswith("// @LINK:"):
                    continue
                required_libs = first_line.split(":")[1].replace("\n", "").replace(",", " ").split()
                break

        for lib in required_libs:
            if lib not in liblist:
                cprint(COLOR_EROR, f"maketool: {name}: library '{lib}' not found\n{' '*10}available: {liblist}")
                os._exit(1)
        return required_libs

    def build_c_to_stt(name, fname):
        global total
        print_info_line(name)

        print_and_exec(f"{CC} -c {name} -o {fname}.o {STT_FLAGS}")
        print_and_exec(f"ar rcs {fname}.a {fname}.o")
        print_and_exec(f"rm {fname}.o")
        total -= 1

    def build_c_to_sys(name, fname, stt_list):
        global total
        print_info_line(name)
        required_libs = get_required_libs(name, stt_list)

        print_and_exec(f"{CC} -c {name} -o {fname}.o {ZAPP_FLAGS}")
        print_and_exec(f"{LD} {LD_FLAGS} -T {TOOLS_DIR}/link_bin.ld -L {OUT_DIR}/zlibs -o " +
                       f"{fname}.elf {OUT_DIR}/make/entry_bin.o {fname}.o " +
                       ' '.join([f'-l{lib[3:]}' for lib in required_libs]))
        print_and_exec(f"rm {fname}.o")
        total -= 1

    def build_c_to_mod(name, fname):
        global total
        print_info_line(name)

        print_and_exec(f"{CC} -c {name} -o {fname}.o {MOD_FLAGS}")
        print_and_exec(f"{SHRD} -o {fname}.pkm {fname}.o")
        print_and_exec(f"rm {fname}.o")
        total -= 1

    def build_c_to_elf(name, fname, liblist):
        global total
        print_info_line(name)
        required_libs = get_required_libs(name, liblist)

        print_and_exec(f"{CC} -c {name} -o {fname}.o {ZAPP_FLAGS}")
        print_and_exec(f"{LD} {LD_FLAGS} -T {TOOLS_DIR}/link_elf.ld -L {OUT_DIR}/zlibs -rpath {OUT_DIR}/zlibs " +
                       f"-o {fname}.elf {OUT_DIR}/make/entry_elf.o {fname}.o -lc " +
                       ' '.join([f'-l{lib[3:]}' for lib in required_libs]))
        print_and_exec(f"rm {fname}.o")
        total -= 1

    def build_c_to_obj(name, fname, dest):
        global total
        print_info_line(name)
        if dest == "lib":
            flags = ZLIB_FLAGS
        elif dest == "exe":
            flags = ZAPP_FLAGS + f" -I {'/'.join(name.split('/')[0:3])}/{INCLUDE_DIR}"
        elif dest == "mod":
            flags = MOD_FLAGS + f" -I {'/'.join(name.split('/')[0:3])}/{INCLUDE_DIR}"
        else:
            cprint(COLOR_EROR, f"unknown type '{dest}' for build_c_to_obj")
            os._exit(1)
        print_and_exec(f"{CC} {flags} -c {name} -o {fname}.o")
        total -= 1

    def link_multifile_elf(name, libs_name):
        objs = files_in_dir_rec(f"{OUT_DIR}/{name}", ".o")
        print_info_line(f"[link] {name}.elf")
        # read link file to get required libs
        required_libs = []
        try:
            with open(f"{name}/{LINK_FILENAME}", "r") as f:
                lines = f.readlines()
                for line in lines:
                    required_libs.extend(line.replace("\n", "").replace(",", " ").split())
        except FileNotFoundError: pass
        for lib in required_libs:
            if lib not in libs_name:
                cprint(COLOR_EROR, f"maketool: {name}: library '{lib}' not found\n{' '*10}available: {libs_name}")
                os._exit(1)
        print_and_exec(f"{LD} {LD_FLAGS} -T {TOOLS_DIR}/link_elf.ld -L {OUT_DIR}/zlibs -rpath {OUT_DIR}/zlibs " +
                          f"-o {OUT_DIR}/{name}.elf {OUT_DIR}/make/entry_elf.o {' '.join(objs)} -lc " +
                            ' '.join([f'-l{lib[3:]}' for lib in required_libs]))

    def link_multifile_lib(name):
        objs = files_in_dir_rec(f"{OUT_DIR}/zlibs/{name}", ".o")
        print_info_line(f"[link] zlibs/{name}.so")
        print_and_exec(f"{SHRD} -o {OUT_DIR}/zlibs/{name}.so {' '.join(objs)}" +
                (f" -L{OUT_DIR}/zlibs -lc" if name != "libc" else ""))

    def link_multifile_mod(name):
        objs = files_in_dir_rec(f"{OUT_DIR}/zlibs/{ZLIBS_MOD}/{name}", ".o")
        print_info_line(f"[link] zlibs/{ZLIBS_MOD}/{name}.pkm")
        print_and_exec(f"{SHRD} -o {OUT_DIR}/zlibs/{ZLIBS_MOD}/{name}.pkm {' '.join(objs)}")


    # detect zlibs
    lib_build_list = []
    mod_build_list = []
    mmf_build_list = [] # multi file module
    stt_build_list = []

    for dir_name in os.listdir(ZLIBS_DIR):
        if not os.path.isdir(f"{ZLIBS_DIR}/{dir_name}"):
            cprint(COLOR_EROR, f"file '{ZLIBS_DIR}/{dir_name}' is not a directory")
            exit(1)

        if dir_name == ZLIBS_MOD:
            continue

        if dir_name == ZLIBS_STT:
            stt_build_list.extend(files_in_dir_rec(f"{ZLIBS_DIR}/{dir_name}", ".c"))
            continue

        lib_build_list.extend(files_in_dir_rec(f"{ZLIBS_DIR}/{dir_name}", ".c"))

    for name in os.listdir(f"{ZLIBS_DIR}/{ZLIBS_MOD}"):
        if not os.path.isdir(f"{ZLIBS_DIR}/{ZLIBS_MOD}/{name}"):
            if not name.endswith(".c"):
                continue
            mod_build_list.append(f"{ZLIBS_DIR}/{ZLIBS_MOD}/{name}")
        else:
            mmf_build_list.extend(files_in_dir_rec(f"{ZLIBS_DIR}/{ZLIBS_MOD}/{name}", ".c"))

    # detect zapps
    bin_build_list = []
    dir_build_list = []
    elf_build_list = []

    for dir_name in os.listdir(ZAPPS_DIR):
        if not os.path.isdir(f"{ZAPPS_DIR}/{dir_name}"):
            cprint(COLOR_EROR, f"file '{ZAPPS_DIR}/{dir_name}' is not a directory")
            exit(1)

        if not os.path.exists(f"{OUT_DIR}/{ZAPPS_DIR}/{dir_name}"):
            cprint(COLOR_EXEC, f"[mkdir] {OUT_DIR}/{ZAPPS_DIR}/{dir_name}")
            os.makedirs(f"{OUT_DIR}/{ZAPPS_DIR}/{dir_name}")

        if dir_name == ZAPPS_BIN:
            for file in os.listdir(f"{ZAPPS_DIR}/{dir_name}"):
                if os.path.isdir(f"{ZAPPS_DIR}/sys/{file}"):
                    cprint(COLOR_EROR, f"direcory {file} not supported in '{ZAPPS_DIR}/sys'")
                    exit(1)
                if file.endswith(".c"):
                    bin_build_list.append(f"{ZAPPS_DIR}/{dir_name}/{file}")
                else:
                    cprint(COLOR_EROR, f"unknown file type '{file}' in '{ZAPPS_DIR}/{dir_name}'")
                    exit(1)
            continue

        for file in os.listdir(f"{ZAPPS_DIR}/{dir_name}"):
            fname = f"{ZAPPS_DIR}/{dir_name}/{file}"
            if os.path.isdir(fname):
                if file in [file.split("/")[-2] for file in dir_build_list]:
                    cprint(COLOR_EROR, f"{file}: multiple command with same name")
                    exit(1)
                dir_build_list.extend(files_in_dir_rec(fname, ".c"))
            elif file.endswith(".c"):
                elf_build_list.append(fname)
            else:
                if file1_newer(f"{OUT_DIR}/{fname}", fname):
                    continue
                cprint(COLOR_EXEC, f"[cp] {fname}")
                print_and_exec(f"cp {fname} {OUT_DIR}/{fname}")

    # check double file names (cmd/*/name.c and cmd/*/name/file1.c)
    monofile = [remove_ext(file.split("/")[-1]) for file in elf_build_list] + list(
               set([file.split("/")[-2] for file in dir_build_list]))
    monofile = set([e for e in monofile if monofile.count(e) > 1])

    if monofile:
        cprint(COLOR_EROR, f"multiple command with same name: {', '.join(monofile)}")
        exit(1)

    # check if zapps need to be rebuild
    total_bin = len(bin_build_list)
    total_dir = len(dir_build_list)
    total_elf = len(elf_build_list)
    total_lib = len(lib_build_list)
    total_mod = len(mod_build_list)
    total_mmf = len(mmf_build_list)
    total_stt = len(stt_build_list)

    elf_build_list = [file for file in elf_build_list if not file1_newer(
            f"{OUT_DIR}/{file.replace('.c', '.elf')}", file)]
    bin_build_list = [file for file in bin_build_list if not file1_newer(
            f"{OUT_DIR}/{file.replace('.c', '.elf')}", file)]
    mod_build_list = [file for file in mod_build_list if not file1_newer(
            f"{OUT_DIR}/{file.replace('.c', '.pkm')}", file)]
    stt_build_list = [file for file in stt_build_list if not file1_newer(
            f"{OUT_DIR}/{file.replace(ZLIBS_STT, '').replace('.c', '.a')}", file)]

    lib_build_list = [file for file in lib_build_list if not (file1_newer(
            f"{OUT_DIR}/{file.replace('.c', '.o')}", file) and file1_newer(
            f"{OUT_DIR}/zlibs/{file.split('/')[1]}.so", file))]

    dir_build_list = [file for file in dir_build_list if not (file1_newer(
            f"{OUT_DIR}/{file.replace('.c', '.o')}", file) and file1_newer(
            f"{OUT_DIR}/{'/'.join(file.split('/')[0:3])}.elf", file))]

    mmf_build_list = [file for file in mmf_build_list if not (file1_newer(
            f"{OUT_DIR}/{file.replace('.c', '.o')}", file) and file1_newer(
            f"{OUT_DIR}/zlibs/{ZLIBS_MOD}/{file.split('/')[2]}.pkm", file))]

    cprint(COLOR_INFO, f"| single file pkm: {len(mod_build_list)} / {total_mod}")
    cprint(COLOR_INFO, f"| multi file pkm:  {len(mmf_build_list)} / {total_mmf}")
    cprint(COLOR_INFO, f"| shared lib:      {len(lib_build_list)} / {total_lib}")
    cprint(COLOR_INFO, f"| static lib:      {len(stt_build_list)} / {total_stt}")
    cprint(COLOR_INFO, f"| single file exe: {len(elf_build_list)} / {total_elf}")
    cprint(COLOR_INFO, f"| multi file exe:  {len(dir_build_list)} / {total_dir}")
    cprint(COLOR_INFO, f"| static exe:      {len(bin_build_list)} / {total_bin}")

    # create directories
    for file in elf_build_list + bin_build_list + lib_build_list + mod_build_list + dir_build_list + mmf_build_list:
        dir_name = file[:max([max(x for x in range(len(file)) if file[x] == "/")])]

        if not os.path.exists(f"{OUT_DIR}/{dir_name}"):
            cprint(COLOR_EXEC, f"[mkdir] {OUT_DIR}/{dir_name}")
            os.makedirs(f"{OUT_DIR}/{dir_name}")

    global total
    total = len(lib_build_list + stt_build_list)

    for name in lib_build_list:
        fname = f"{OUT_DIR}/{remove_ext(name)}"
        threadable_call(build_c_to_obj, (name, fname, "lib"))

    for name in stt_build_list:
        fname = f"{OUT_DIR}/{ZLIBS_DIR}/{remove_ext(name.split('/')[-1])}"
        threadable_call(build_c_to_stt, (name, fname))

    while total:
        # wait for all threads to finish
        sleep(0.05)

    # linking libs
    to_link = list(set([f"{name.split('/')[1]}" for name in lib_build_list]))

    if "libc" in to_link:
        to_link.remove("libc")
        to_link.insert(0, "libc")

    for name in to_link:
        link_multifile_lib(name)

    total = len(elf_build_list) + len(bin_build_list) + len(mod_build_list) + len(dir_build_list) + len(mmf_build_list)

    # get .so files
    libs_name = [e[:-3] for e in files_in_dir(f"{OUT_DIR}/zlibs", ".so")]
    stts_name = [e[:-2] for e in files_in_dir(f"{OUT_DIR}/zlibs", ".a")]

    for name in mod_build_list:
        fname = f"{OUT_DIR}/{remove_ext(name)}"
        threadable_call(build_c_to_mod, (name, fname))

    for name in mmf_build_list:
        fname = f"{OUT_DIR}/{remove_ext(name)}"
        threadable_call(build_c_to_obj, (name, fname, "mod"))

    for name in elf_build_list:
        fname = f"{OUT_DIR}/{remove_ext(name)}"
        threadable_call(build_c_to_elf, (name, fname, libs_name + stts_name))

    for name in bin_build_list:
        fname = f"{OUT_DIR}/{remove_ext(name)}"
        threadable_call(build_c_to_sys, (name, fname, stts_name))

    for name in dir_build_list:
        fname = f"{OUT_DIR}/{remove_ext(name)}"
        threadable_call(build_c_to_obj, (name, fname, "exe"))

    while total:
        # wait for all threads to finish
        sleep(0.05)

    # linking multi file zapps
    for name in list(set(["/".join(name.split("/")[0:3]) for name in dir_build_list])):
        link_multifile_elf(name, libs_name + stts_name)

    # linking multi file mods
    for name in list(set([name.split("/")[2] for name in mmf_build_list])):
        link_multifile_mod(name)

def make_iso(force = False, more_option = False):
    elf_image()
    gen_disk(False)

    if file_exists("profanOS.iso") and file1_newer("profanOS.iso", "kernel.elf") and (
            file1_newer("profanOS.iso", "initrd.bin") and not force):
        return cprint(COLOR_INFO, "profanOS.iso is up to date")

    cprint(COLOR_INFO, "building iso...")
    print_and_exec(f"mkdir -p {OUT_DIR}/isodir/boot/grub")
    print_and_exec(f"cp kernel.elf {OUT_DIR}/isodir/boot/")
    print_and_exec(f"cp initrd.bin {OUT_DIR}/isodir/boot/")

    if more_option:
        print_and_exec(f"cp boot/full.cfg {OUT_DIR}/isodir/boot/grub/grub.cfg")
    else:
        print_and_exec(f"cp boot/classic.cfg {OUT_DIR}/isodir/boot/grub/grub.cfg")

    print_and_exec("grub-mkrescue -o profanOS.iso out/isodir/")


def get_kernel_version(print_info = True, add_editing = False):
    path = os.path.dirname(os.path.abspath(__file__))

    info = "unknown"

    with open(f"{path}/../include/kernel/system.h", "r") as f:
        for line in f:
            if "KERNEL_VERSION" in line:
                info = line.split(" ")[-1][1:-2]
                if not add_editing:
                    break
            if "KERNEL_EDIT" not in line:
                continue
            info += f" ({line.split(' ')[-1][1:-2]})"
            break

    if print_info:
        print(info)
    return info


def write_build_logs():
    print_info_line("generating build logs")

    def docmd_or_unknown(cmd):
        try:
            return os.popen(cmd).read().splitlines()[0]
        except:
            return "unknown"

    try:
        user_name = os.getlogin()
    except:
        user_name = "unknown"

    try:
        linux_dist = os.popen("lsb_release -d").read().splitlines()[0].split(":")[1].strip()
    except:
        linux_dist = "unknown"

    text = "UTC TIME  " + datetime.datetime.now(datetime.timezone.utc).strftime(
        "%Y-%m-%d %H:%M:%S"
    ) + "\n"
    text += f"    HOST  {os.uname().nodename} ({linux_dist}, {os.uname().sysname}) by {user_name}\n"
    text += f"  KERNEL  profanOS {get_kernel_version(False, True)}\n"
    text += f"      CC  {docmd_or_unknown(f'{CC} --version')}\n"
    text += f"      LD  {docmd_or_unknown('ld --version')}\n"
    text += f"  PYTHON  {docmd_or_unknown('python3 --version')}\n"
    text += f"    GRUB  {docmd_or_unknown('grub-mkrescue --version')}\n"
    text += f"GIT HASH  {docmd_or_unknown('git rev-parse HEAD')}\n"
    text += f"GIT REPO  {docmd_or_unknown('git remote get-url origin')}"
    text += f" [{docmd_or_unknown('git rev-parse --abbrev-ref HEAD')}]\n"

    with open(f"{OUT_DIR}/disk/user/build.log", "w") as f:
        f.write(text)


def add_src_to_disk():
    print_and_exec(f"mkdir -p {OUT_DIR}/disk/user/src")
    for dir_name in [ZAPPS_DIR] + [ZLIBS_DIR]:
        print_and_exec(f"cp -r {dir_name} {OUT_DIR}/disk/user/src")

    print_and_exec(f"mkdir -p {OUT_DIR}/disk/user/src/include")
    for dir_name in KERNEL_HEADERS:
        print_and_exec(f"cp -r {dir_name} {OUT_DIR}/disk/user/src/include")

    print_and_exec(f"mkdir -p {OUT_DIR}/disk/user/src/kernel")
    for dir_name in KERNEL_SRC:
        print_and_exec(f"cp -r {dir_name} {OUT_DIR}/disk/user/src/kernel")

    print_and_exec(f"mkdir -p {OUT_DIR}/disk/user/src/build")
    print_and_exec(f"cp {TOOLS_DIR}/*.c {TOOLS_DIR}/*.ld {OUT_DIR}/disk/user/src/build")


def gen_disk(force=True, with_src=False):

    if file_exists("initrd.bin") and not force:
        return

    build_disk_elfs()

    cprint(COLOR_INFO, "generating initrd.bin...")
    print_and_exec(f"rm -Rf {OUT_DIR}/disk")

    for dir_name in HDD_MAP:
        print_and_exec(f"mkdir -p {OUT_DIR}/disk/{dir_name}")

        if HDD_MAP[dir_name] is None:
            continue

        if isinstance(HDD_MAP[dir_name], str):
            if dir_name == "lib":
                for elm in os.listdir(HDD_MAP[dir_name]):
                    if os.path.isfile(f"{HDD_MAP[dir_name]}/{elm}"):
                        print_and_exec(f"cp {HDD_MAP[dir_name]}/{elm} {OUT_DIR}/disk/{dir_name}")
                    elif elm == ZLIBS_MOD:
                        if not os.path.exists(f"{OUT_DIR}/disk/{dir_name}/{elm}"):
                            os.makedirs(f"{OUT_DIR}/disk/{dir_name}/{elm}")
                        for mod in os.listdir(f"{HDD_MAP[dir_name]}/{elm}"):
                            if not os.path.isfile(f"{HDD_MAP[dir_name]}/{elm}/{mod}"):
                                continue
                            print_and_exec(f"cp {HDD_MAP[dir_name]}/{elm}/{mod} {OUT_DIR}/disk/{dir_name}/{elm}")
                    elif not elm.startswith("lib"):
                        print_and_exec(f"cp -r {HDD_MAP[dir_name]}/{elm} {OUT_DIR}/disk/{dir_name}")

            elif dir_name == "bin":
                for elm in os.listdir(HDD_MAP[dir_name]):
                    if os.path.isfile(f"{HDD_MAP[dir_name]}/{elm}"):
                        print_and_exec(f"cp {HDD_MAP[dir_name]}/{elm} {OUT_DIR}/disk/{dir_name}")
                    if not os.path.exists(f"{OUT_DIR}/disk/{dir_name}/{elm}"):
                        os.makedirs(f"{OUT_DIR}/disk/{dir_name}/{elm}")
                    for file in os.listdir(f"{HDD_MAP[dir_name]}/{elm}"):
                        if os.path.isdir(f"{HDD_MAP[dir_name]}/{elm}/{file}"):
                            continue
                        print_and_exec(f"cp {HDD_MAP[dir_name]}/{elm}/{file} {OUT_DIR}/disk/{dir_name}/{elm}")

            else:
                print_and_exec(f"cp -r {HDD_MAP[dir_name]}/* {OUT_DIR}/disk/{dir_name} 2> /dev/null || true")

            continue

        for e in HDD_MAP[dir_name]:
            if not os.path.exists(e): continue
            print_and_exec(f"cp -r {e}/* {OUT_DIR}/disk/{dir_name}")

    if with_src:
        add_src_to_disk()

    if LOG_FILE:
        write_build_logs()

    print_info_line("copy sys/ directory")
    print_and_exec(f"gcc -c {TOOLS_DIR}/entry_elf.c -o {OUT_DIR}/disk/sys/zentry.o {ZAPP_FLAGS}")
    print_and_exec(f"cp {OUT_DIR}/make/ldkernel.map {OUT_DIR}/disk/sys/ 2> /dev/null || true")

    for dir_name in ZHEADERS:
        if not (os.path.exists(dir_name) or with_src):
            break
    else:
        print_and_exec(f"mkdir -p {OUT_DIR}/disk/sys/include")
        for dir_name in ZHEADERS:
            if not os.path.exists(dir_name):
                continue
            for e in os.listdir(dir_name):
                print_and_exec(f"cp -r {dir_name}/{e} {OUT_DIR}/disk/sys/include")

    if not file_exists(f"{OUT_DIR}/make/mkfsv4"):
        cprint(COLOR_INFO, "building mkfsv4...")
        print_and_exec(f"mkdir -p {OUT_DIR}/make")
        print_and_exec(f"{CC} -o {OUT_DIR}/make/mkfsv4 -Wall -Wextra -g {TOOLS_DIR}/mkfsv4/*.c {TOOLS_DIR}/mkfsv4/*/*.c")

    cprint(COLOR_INFO, "building initrd.bin...")
    print_and_exec(("valgrind "if DEBUG_MKFS else "") + f"./{OUT_DIR}/make/mkfsv4 -t \"$(pwd)/{OUT_DIR}/disk\" initrd.bin")


def qemu_run(kvm = False, audio = False, net_debug = False):
    make_iso()

    qemu_cmd = QEMU_KVM if kvm else QEMU_SPL
    qemu_args = QEMU_FLAGS

    if audio:
        qemu_args += f" {QEMU_AUDIO}"

    if net_debug:
        qemu_cmd += f" {QEMU_NETDG}"

    cprint(COLOR_INFO, "starting qemu...")

    print_and_exec(f"{qemu_cmd} -cdrom profanOS.iso -boot order=d {qemu_args}")

def make_help():
    help_lines = (
        ("make [help]", "show this help message"),
        None,
        ("make kernel",     "build the kernel in elf format"),
        ("make disk",       "build classic disk image"),
        ("make bdisk",      "build disk image with source code"),
        None,
        ("make iso",        "build the iso image of profanOS"),
        ("make miso",       "build the iso with more grub options"),
        None,
        ("make addons",     "start graphical addons selection"),
        ("make gaddons",    "install automatically recommended addons"),
        None,
        ("make clean",      "delete all build files"),
        ("make fclean",     "reset the repository"),
        None,
        ("make run",        "run the profanOS.iso in qemu"),
        ("make krun",       "run the profanOS.iso with kvm"),
        ("make srun",       "run the profanOS.iso with sound"),
        ("make run_ndbg",   "run the profanOS.iso with network debug")
    )

    for e in help_lines:
        if e is None:
            print()
            continue
        command, description = e
        cprint(COLOR_INFO ,f"{command.upper():<15} {description}")

    cprint(COLOR_INFO, "\nYou can cross the command like:")
    cprint(COLOR_INFO, " MAKE ADDONS BDISK ISO to build the iso with all options")
    cprint(COLOR_INFO, "You can also use tools/ directory to more options...")


assos = {
    "kernel": elf_image,
    "help": make_help,
    "disk": lambda: gen_disk(True),
    "bdisk": lambda: gen_disk(True, True),
    "iso": lambda: make_iso(True),
    "miso": lambda: make_iso(True, True),
    "run": lambda: qemu_run(),
    "krun": lambda: qemu_run(True),
    "srun": lambda: qemu_run(False, True),
    "run_ndbg": lambda: qemu_run(False, False, True),
    "kver": get_kernel_version,
}


def main():
    if len(sys.argv) < 2:
        print("please use the Makefile")
        return
    arg = sys.argv[1]

    if arg in assos:
        assos[arg]()
    else:
        print("unknown argument, please use the Makefile")
        exit(1)


if __name__ == "__main__": main()
else: print("mhhh, akyzo ?")
