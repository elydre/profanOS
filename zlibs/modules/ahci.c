/*****************************************************************************\
|   === ahci.c : 2025 ===                                                     |
|                                                                             |
|    -                                                             .pi0iq.    |
|                                                                 d"  . `'b   |
|    This file is part of profanOS and is released under          q. /|\  "   |
|    the terms of the GNU General Public License                   `// \\     |
|                                                                  //   \\    |
|   === elydre : https://github.com/elydre/profanOS ===         #######  \\   |
\*****************************************************************************/

#include <minilib.h>

#include <kernel/snowflake.h>
#include <kernel/scubasuit.h>
#include <kernel/process.h>
#include <kernel/butterfly.h>
#include <kernel/afft.h>
#include <drivers/pci.h>
#include <system.h>

#define AHCI_MAX_DISKS 32 // 32 is the max on one controler

#define get_phys_addr(x) (void *) scuba_get_phys(process_get_dir(process_get_pid()), x)
#define alloc_page(x) (void *) mem_alloc(4096 * (x), SNOW_KERNEL, 0x1000)


static void *calloc_page(int num) {
    void *ptr = alloc_page(num);
    mem_set(ptr, 0, 4096 * num);
    return ptr;
}

/* Error codes:
 * 1 : No available slot
 * 2 : Port hung
 * 3 : Disk error
 * 4 : Drive not found
 */

#define HBA_DET_PRESENT     3
#define HBA_IPM_ACTIVE      1
#define SATA_READ_DMA_EX    0x25
#define SATA_WRITE_DMA_EX   0x35
#define SATA_IDENTIFY_DEVICE 0xEC
#define HBA_CMD_CR          (1 << 15)
#define HBA_CMD_FR          (1 << 14)
#define HBA_CMD_FRE         (1 << 4)
#define HBA_CMD_ST          (1)
#define SATA_BUSY           0x80
#define SATA_DRQ            0x08

typedef volatile struct {
    uint32_t clb;
    uint32_t clbu;
    uint32_t fb;
    uint32_t fbu;
    uint32_t is;
    uint32_t ie;
    uint32_t cmd;
    uint32_t res0;
    uint32_t tfd;
    uint32_t sig;
    uint32_t ssts;
    uint32_t sctl;
    uint32_t serr;
    uint32_t sact;
    uint32_t ci;
    uint32_t sntf;
    uint32_t fbs;
    uint32_t res1[11];
    uint32_t vs[4];
} HBA_port_t;

typedef volatile struct {
    uint32_t cap;
    uint32_t ghc;
    uint32_t is;
    uint32_t pi;
    uint32_t vs;
    uint32_t ccc_ctl;
    uint32_t ccc_ports;
    uint32_t em_loc;
    uint32_t em_ctl;
    uint32_t cap2;
    uint32_t bohc;
    uint8_t reserved[116];
    uint8_t vendorRegisters[96];
    HBA_port_t ports[1];
} HBA_data_t;

typedef struct {
    uint8_t FIS_Type;

    uint8_t pmport : 4;
    uint8_t reserved0 : 3;
    uint8_t c : 1;

    uint8_t command;
    uint8_t feature_low;

    uint8_t lba0;
    uint8_t lba1;
    uint8_t lba2;
    uint8_t dev;

    uint8_t lba3;
    uint8_t lba4;
    uint8_t lba5;
    uint8_t feature_high;

    uint8_t countl;
    uint8_t counth;
    uint8_t isync_cmd_complete;
    uint8_t ctrl_reg;

    uint32_t reserved1;
} FIS_host2dev_t;

typedef struct {
    uint8_t cfl : 5;
    uint8_t a : 1;
    uint8_t w : 1;
    uint8_t p : 1;
    uint8_t r : 1;
    uint8_t b : 1;
    uint8_t c : 1;
    uint8_t reserved0 : 1;
    uint8_t pmp : 4;

    uint16_t prdtl;

    volatile uint32_t prdbc;

    uint32_t ctba;
    uint32_t ctbau;

    uint32_t reserved1[4];
} HBA_cmd_header_t;

typedef struct {
    uint32_t dba;
    uint32_t dbau;
    uint32_t reserved0;

    uint32_t dbc : 22;
    uint32_t reserved1 : 9;
    uint32_t i : 1;
} HBA_phys_region_t;

typedef struct {
    uint8_t cfis[64];
    uint8_t acmd[16];
    uint8_t res0[48];
    HBA_phys_region_t prdt_entry[1];
} HBA_comd_table_t;

typedef struct {
    uint16_t gen_cfg;
    uint16_t unused0[9];
    char serial_number[20];
    uint16_t unused1[3];
    char firmware_rev[8];
    char model_number[40];
    uint16_t sectors_per_int;
    uint16_t reserved0;
    uint16_t capabilities[2];
    uint16_t unused2[2];
    uint16_t valid_values;
    uint16_t unused3[5];
    uint16_t multi_sector;
    uint32_t user_addressable_sectors;
    uint16_t unused4[13];
    uint16_t max_queue_depth;
    uint64_t reserved1;
    uint16_t major_version;
    uint16_t minor_version;
    uint32_t command_sets_supported;
    uint16_t command_extension_supported;
    uint32_t command_sets_enabled;
    uint16_t command_set_default;
    uint16_t ultra_dma;
    uint16_t security_erase_time;
    uint16_t e_security_erase_time;
    uint16_t power_mgmt_val;
    uint16_t master_password_rev;
    uint16_t hw_reset_result;
    uint16_t acoustic_mgmt;
    uint16_t streaming[5];
    uint64_t total_sectors;
    uint32_t unused5;
    uint16_t logical_sector_size;
    uint16_t unused6[10];
    uint32_t words_per_logical_sector;
    uint16_t unused7[136];
    uint16_t checksum;
} __attribute__((packed)) sata_identify_pck_t;

typedef struct {
    HBA_data_t *abar;
    HBA_port_t *port;
    void    *clb;
    void    *fb;
    void    *ctba[32];
    void    *unused[28]; // Even out the data size to 256 bytes
} ahci_port_t;

typedef struct {
    ahci_port_t *port;
    uint64_t sector_count;
} ahci_disk_t;

uint32_t ahci_base = 0;

ahci_disk_t disks[AHCI_MAX_DISKS];
int num_disks = 0;

static uint32_t find_cmdslot(ahci_port_t *aport) {
    HBA_port_t *port = aport->port;
    uint32_t slots = (port->sact | port->ci);
    uint32_t cmdslots = (aport->abar->cap & 0x0f00) >> 8;
    for (uint32_t i = 0; i < cmdslots; i++) {
        if ((slots & 1) == 0)
            return i;
        slots >>= 1;
    }
    return 0xFFFFFFFF;
}

static uint8_t ahci_identify_device(ahci_port_t *aport, void *buf) {
    HBA_port_t *port = aport->port;
    port->is = 0xFFFFFFFF;
    uint32_t slot = find_cmdslot(aport);
    if (slot == 0xFFFFFFFF)
        return 1;

    HBA_cmd_header_t *cmdheader = (HBA_cmd_header_t *)aport->clb;
    cmdheader += slot;
    cmdheader->cfl = sizeof(FIS_host2dev_t) / sizeof(uint32_t);
    cmdheader->w = 0;

    HBA_comd_table_t *cmdtable = (HBA_comd_table_t *)aport->ctba[slot];

    cmdtable->prdt_entry[0].dba = (uint32_t) get_phys_addr(buf);
    cmdtable->prdt_entry[0].dbau = 0;
    cmdtable->prdt_entry[0].dbc = 511;
    cmdtable->prdt_entry[0].i = 1;

    FIS_host2dev_t *cmdfis = (FIS_host2dev_t *)(&cmdtable->cfis);

    cmdfis->FIS_Type = 0x27; // Host to device
    cmdfis->c = 1;
    cmdfis->command = SATA_IDENTIFY_DEVICE;

    cmdfis->dev = 1 << 6;

    for (uint32_t spin = 0; spin < 1000000; spin++) {
        if (!(port->tfd & (SATA_BUSY | SATA_DRQ)))
            break;
    }
    if ((port->tfd & (SATA_BUSY | SATA_DRQ)))
        return 2;

    port->ci = (1 << slot);

    while (1) {
        if (!(port->ci & (1 << slot)))
            break;
        if (port->is & (1 << 30))
            return 3;
    }

    if (port->is & (1 << 30))
        return 3;

    return 0;
}

static uint8_t ahci_read_sectors_internal(ahci_port_t *aport, uint32_t startl, uint32_t starth, uint32_t count, uint8_t *buf) {
    HBA_port_t *port = aport->port;
    port->is = 0xFFFFFFFF;
    uint32_t slot = find_cmdslot(aport);
    if (slot == 0xFFFFFFFF)
        return 1;

    HBA_cmd_header_t *cmdheader = (HBA_cmd_header_t *)aport->clb;
    cmdheader += slot;
    cmdheader->cfl = sizeof(FIS_host2dev_t) / sizeof(uint32_t);
    cmdheader->w = 0;

    HBA_comd_table_t *cmdtable = (HBA_comd_table_t *)aport->ctba[slot];

    cmdtable->prdt_entry[0].dba = (uint32_t)get_phys_addr(buf);
    cmdtable->prdt_entry[0].dbau = 0;
    cmdtable->prdt_entry[0].dbc = (count * 512) - 1;
    cmdtable->prdt_entry[0].i = 1;

    FIS_host2dev_t *cmdfis = (FIS_host2dev_t *)(&cmdtable->cfis);

    cmdfis->FIS_Type = 0x27; // Host to device
    cmdfis->c = 1;
    cmdfis->command = SATA_READ_DMA_EX;

    cmdfis->lba0 = (uint8_t)startl;
    cmdfis->lba1 = (uint8_t)(startl >> 8);
    cmdfis->lba2 = (uint8_t)(startl >> 16);
    cmdfis->dev = 1 << 6;

    cmdfis->lba3 = (uint8_t)(startl >> 24);
    cmdfis->lba4 = (uint8_t)(starth);
    cmdfis->lba5 = (uint8_t)(starth >> 8);

    cmdfis->countl = (count & 0xFF);
    cmdfis->counth = (count >> 8);

    for (uint32_t spin = 0; spin < 1000000; spin++) {
        if (!(port->tfd & (SATA_BUSY | SATA_DRQ)))
            break;
    }
    if ((port->tfd & (SATA_BUSY | SATA_DRQ)))
        return 2;

    port->ci = (1 << slot);

    while (1) {
        if (!(port->ci & (1 << slot)))
            break;
        if (port->is & (1 << 30))
            return 3;
    }

    if (port->is & (1 << 30))
        return 3;

    return 0;
}

static uint8_t ahci_write_sectors_internal(ahci_port_t *aport, uint32_t startl, uint32_t starth, uint32_t count, uint8_t *buf) {
    HBA_port_t *port = aport->port;
    port->is = 0xFFFFFFFF;
    uint32_t slot = find_cmdslot(aport);
    if (slot == 0xFFFFFFFF)
        return 1;

    HBA_cmd_header_t *cmdheader = (HBA_cmd_header_t *)aport->clb;
    cmdheader += slot;
    cmdheader->cfl = sizeof(FIS_host2dev_t) / sizeof(uint32_t);
    cmdheader->w = 1; // We are writing this time

    HBA_comd_table_t *cmdtable = (HBA_comd_table_t *)aport->ctba[slot];

    cmdtable->prdt_entry[0].dba = (uint32_t)get_phys_addr(buf);
    cmdtable->prdt_entry[0].dbau = 0;
    cmdtable->prdt_entry[0].dbc = (count * 512) - 1;
    cmdtable->prdt_entry[0].i = 1;

    FIS_host2dev_t *cmdfis = (FIS_host2dev_t *)(&cmdtable->cfis);

    cmdfis->FIS_Type = 0x27; // Host to device
    cmdfis->c = 1;
    cmdfis->command = SATA_WRITE_DMA_EX;

    cmdfis->lba0 = (uint8_t)startl;
    cmdfis->lba1 = (uint8_t)(startl >> 8);
    cmdfis->lba2 = (uint8_t)(startl >> 16);
    cmdfis->dev = 1 << 6;

    cmdfis->lba3 = (uint8_t)(startl >> 24);
    cmdfis->lba4 = (uint8_t)(starth);
    cmdfis->lba5 = (uint8_t)(starth >> 8);

    cmdfis->countl = (count & 0xFF);
    cmdfis->counth = (count >> 8);

    for (uint32_t spin = 0; spin < 1000000; spin++) {
        if (!(port->tfd & (SATA_BUSY | SATA_DRQ)))
            break;
    }
    if ((port->tfd & (SATA_BUSY | SATA_DRQ)))
        return 2;

    port->ci = (1 << slot);

    while (1) {
        if (!(port->ci & (1 << slot)))
            break;
        if (port->is & (1 << 30))
            return 3;
    }

    if (port->is & (1 << 30))
        return 3;

    return 0;
}

static void initialize_port(ahci_port_t *aport) {
    HBA_port_t *port = aport->port;
    port->cmd &= ~HBA_CMD_ST;
    port->cmd &= ~HBA_CMD_FRE;

    while ((port->cmd & HBA_CMD_FR) || (port->cmd & HBA_CMD_CR))
        ;

    void *mapped_clb = alloc_page(1);
    mem_set(mapped_clb, 0, 4096);
    port->clb = (uint32_t)get_phys_addr(mapped_clb);
    port->clbu = 0;
    aport->clb = mapped_clb;

    void *mapped_fb = alloc_page(1);
    mem_set(mapped_fb, 0, 4096);
    port->fb = (uint32_t)get_phys_addr(mapped_fb);
    port->fbu = 0;
    aport->fb = mapped_fb;

    HBA_cmd_header_t *cmdheader = (HBA_cmd_header_t *)mapped_clb;

    for (uint8_t i = 0; i < 32; i++) {
        cmdheader[i].prdtl = 1;
        void *ctba_buf = calloc_page(1);
        aport->ctba[i] = ctba_buf;
        cmdheader[i].ctba = (uint32_t)get_phys_addr(ctba_buf);
        cmdheader[i].ctbau = 0;
    }

    while (port->cmd & HBA_CMD_CR)
        ;
    port->cmd |= HBA_CMD_FRE;
    port->cmd |= HBA_CMD_ST;
}

static int is_sata(HBA_port_t *port) {
    uint8_t ipm = (port->ssts >> 8) & 0xF;
    uint8_t det = (port->ssts) & 0xF;

    return (det == HBA_DET_PRESENT && ipm == HBA_IPM_ACTIVE);
}

static void initialize_abar(HBA_data_t *abar) {
    uint32_t pi = abar->pi;

    for (uint8_t i = 0; i < 32; i++) {
        if (pi & 1) {
            // kprintf("[AHCI] Found port %x\n", i);

            if (is_sata(&abar->ports[i])) {
                disks[num_disks].port->abar = abar;
                disks[num_disks].port->port = &abar->ports[i];

                initialize_port(disks[num_disks].port);

                sata_identify_pck_t *info = calloc_page(1);
                kprintf("[AHCI] Identifying device: %s\n", ahci_identify_device(disks[num_disks].port, info) == 0 ? "OK" : "FAIL");

                char name[41] = {0};
                for (int i = 0; i < 40; i += 2) {
                    name[i] = info->model_number[i + 1];
                    name[i + 1] = info->model_number[i];
                }

                for (int j = 39; j >= 0 && name[j] == ' '; j--)
                    name[j] = 0;

                kprintf("[AHCI] Detected SATA drive: %s, %d sectors\n", name, (uint32_t) info->total_sectors & 0xFFFFFFFF);
                disks[num_disks].sector_count = info->total_sectors;

                free(info);

                if (++num_disks >= AHCI_MAX_DISKS)
                    return;
            }
        }
        pi >>= 1;
    }
}

uint8_t ahci_read_sectors(uint16_t drive_num, uint64_t start_sector, uint32_t count, void *buf) {
    scuba_call_map((void *) ahci_base, (void *) ahci_base, 1);

    if (disks[drive_num].port->abar != 0)
        return ahci_read_sectors_internal(disks[drive_num].port, start_sector & 0xFFFFFFFF, (start_sector >> 32) & 0xFFFFFFFF, count, buf);
    else
        return 4;
}

uint8_t ahci_write_sectors(uint16_t drive_num, uint64_t start_sector, uint32_t count, void *buf) {
    scuba_call_map((void *) ahci_base, (void *) ahci_base, 1);

    if (disks[drive_num].port->abar != 0)
        return ahci_write_sectors_internal(disks[drive_num].port, start_sector & 0xFFFFFFFF, (start_sector >> 32) & 0xFFFFFFFF, count, buf);
    else
        return 4;
}

int drive_exists(uint16_t drive_num) {
    return drive_num < 256 && (disks[drive_num].port->abar != 0);
}

int afft_to_drive_num[AFFT_MAX];

static int ahci_read(uint32_t afft_id, void *buffer, uint32_t offset, uint32_t size) {
    int drive_num = afft_to_drive_num[afft_id];
    if (drive_num < 0)
        return -1;

    // the offset and size can be unaligned, if they are, we need a temporary buffer to read the full sectors and then copy the relevant data to the output buffer

    uint32_t sector_size = 512;
    uint32_t start_sector = offset / sector_size;
    uint32_t end_sector = (offset + size - 1) / sector_size;
    uint32_t sector_count = end_sector - start_sector + 1;

    void *temp_buffer = alloc_page((sector_count * sector_size + 4095) / 4096);
    uint8_t result = ahci_read_sectors(drive_num, start_sector, sector_count, temp_buffer);
    if (result != 0) {
        free(temp_buffer);
        return -1;
    }

    uint32_t offset_in_first_sector = offset % sector_size;
    mem_copy(buffer, temp_buffer + offset_in_first_sector, size);
    free(temp_buffer);
    return 0;
}

static int ahci_write(uint32_t afft_id, void *data, uint32_t offset, uint32_t size) {
    int drive_num = afft_to_drive_num[afft_id];
    if (drive_num < 0)
        return -1;

    uint32_t sector_size = 512;
    uint32_t start_sector = offset / sector_size;
    uint32_t end_sector = (offset + size - 1) / sector_size;
    uint32_t sector_count = end_sector - start_sector + 1;

    void *temp_buffer = alloc_page((sector_count * sector_size + 4095) / 4096);

    // if the write is not sector aligned, we need to read the existing data of the first and last sectors to avoid overwriting the unaligned parts
    if (offset % sector_size != 0 || size % sector_size != 0) {
        uint8_t result = ahci_read_sectors(drive_num, start_sector, sector_count, temp_buffer);
        if (result != 0) {
            free(temp_buffer);
            return -1;
        }
    }

    uint32_t offset_in_first_sector = offset % sector_size;
    mem_copy(temp_buffer + offset_in_first_sector, data, size);

    uint8_t result = ahci_write_sectors(drive_num, start_sector, sector_count, temp_buffer);
    free(temp_buffer);
    if (result != 0)
        return -1;

    return 0;
}

static int ahci_cmd(uint32_t afft_id, uint32_t cmd, void *arg) {
    (void) afft_id;

    if (cmd == AFFTC_DISK_GETSIZE) {
        *(uint32_t *) arg = (disks->sector_count & 0xFFFFFFFF) * 512; // TODO save real sector size
        return 0;
    }

    return -1;
}

int __init(void) {
    kprintf_serial("[ahci mod] Initializing AHCI module...\n");

    pci_device_t *device = pci_find_array((pci_findme_t[]) {
        {0x8086, 0x2922},
        {0x8086, 0x31E3},
    }, 2);

    if (device == NULL)
        return 2;

    ahci_base = device->bar[5] & 0xFFFFFFF0;
    pci_enable_bus_master(device);
    pci_write_config(device, 0x04, pci_read_config(device, 0x04) | 0x6);

    ahci_port_t *ports = calloc_page(AHCI_MAX_DISKS / 16 + 1);

    for (int i = 0; i < AHCI_MAX_DISKS; i++)
        disks[i].port = ports + i;

    scuba_call_map((void *) ahci_base, (void *) ahci_base, 1);

    initialize_abar((HBA_data_t *) ahci_base);

    for (int i = 0; i < AFFT_MAX; i++)
        afft_to_drive_num[i] = -1;

    char name[10]; // ahci0 - ahci255
    str_copy(name, "ahci");

    int afft_id;

    for (int i = 0; i < num_disks; i++) {
        int2str(i, name + 4);

        afft_id = afft_register(AFFT_AUTO, ahci_read, ahci_write, ahci_cmd, name);

        if (afft_id < 0) {
            sys_error("[ahci mod] Failed to register AHCI drive %d", i);
            continue;
        }

        if (SID_IS_NULL(kfu_afft_create("/dev", name, afft_id))) {
            sys_error("[ahci mod] Failed to create device for AHCI drive %d", i);
            continue;
        }

        afft_to_drive_num[afft_id] = i;
    }

    kprintf_serial("[ahci mod] AHCI module initialized, %d drives found\n", num_disks);

    return num_disks ? 0 : 2;
}

void *__module_func_array[] = {
    (void *) 0xF3A3C4D4, // magic
    ahci_read_sectors,
    ahci_write_sectors,
    drive_exists,
};
