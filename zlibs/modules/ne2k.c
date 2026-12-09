/*****************************************************************************\
|   === ne2k.c : 2026 ===                                                     |
|                                                                             |
|    NE2000 / Realtek 8029 network driver as kernel module         .pi0iq.    |
|                                                                 d"  . `'b   |
|    This file is part of profanOS and is released under          q. /|\  "   |
|    the terms of the GNU General Public License                   `// \\     |
|                                                                  //   \\    |
|   === elydre : https://github.com/elydre/profanOS ===         #######  \\   |
\*****************************************************************************/

#include <drivers/pci.h>
#include <cpu/ports.h>
#include <cpu/isr.h>
#include <minilib.h>
#include <system.h>

#include <modules/eth.h>

static inline void insw(uint16_t port, void *buffer, uint32_t count) {
    asm volatile("rep insw"
                 : "+D"(buffer), "+c"(count)
                 : "d"(port)
                 : "memory");
}

static inline void outsw(uint16_t port, const void *buffer, uint32_t count) {
    asm volatile("rep outsw"
                 : "+S"(buffer), "+c"(count)
                 : "d"(port)
                 : "memory");
}

typedef unsigned long ne_irq_flags_t;

static inline ne_irq_flags_t irq_save_disable(void) {
    ne_irq_flags_t flags;

    __asm__ volatile (
        "pushfl\n"
        "popl %0\n"
        "cli"
        : "=r"(flags)
        :
        : "memory"
    );

    return flags;
}

// Restaure l'état précédent des interruptions.
static inline void irq_restore(ne_irq_flags_t flags) {
    __asm__ volatile (
        "pushl %0\n"
        "popfl"
        :
        : "r"(flags)
        : "memory", "cc"
    );
}

#define NE_REG_CR       0x00
#define NE_REG_PSTART   0x01
#define NE_REG_PSTOP    0x02
#define NE_REG_BNRY     0x03
#define NE_REG_TPSR     0x04
#define NE_REG_TBCR0    0x05
#define NE_REG_TBCR1    0x06
#define NE_REG_ISR      0x07
#define NE_REG_RSAR0    0x08
#define NE_REG_RSAR1    0x09
#define NE_REG_RBCR0    0x0A
#define NE_REG_RBCR1    0x0B
#define NE_REG_RCR      0x0C
#define NE_REG_TCR      0x0D
#define NE_REG_DCR      0x0E
#define NE_REG_IMR      0x0F
#define NE_REG_DATA     0x10
#define NE_REG_RESET    0x1F

/* Page 1 */
#define NE_REG_PAR0     0x01
#define NE_REG_CURR     0x07
#define NE_REG_MAR0     0x08

/* Command register */
#define NE_CR_STP       0x01
#define NE_CR_STA       0x02
#define NE_CR_TXP       0x04
#define NE_CR_RD0       0x08
#define NE_CR_RD1       0x10
#define NE_CR_RD2       0x20
#define NE_CR_PAGE0     0x00
#define NE_CR_PAGE1     0x40

/* ISR bits (write-one-to-clear) */
#define NE_ISR_PRX      0x01
#define NE_ISR_PTX      0x02
#define NE_ISR_RXE      0x04
#define NE_ISR_TXE      0x08
#define NE_ISR_OVW      0x10
#define NE_ISR_CNT      0x20
#define NE_ISR_RDC      0x40
#define NE_ISR_RST      0x80

#define NE_IMR_PRXE     0x01
#define NE_IMR_PTXE     0x02
#define NE_IMR_RXEE     0x04
#define NE_IMR_TXEE     0x08
#define NE_IMR_OVWE     0x10
#define NE_IMR_CNTE     0x20

#define NE_DCR_WTS      0x01
#define NE_DCR_FT0      0x20

#define NE_RCR_AB       0x04
#define NE_RCR_AM       0x08
#define NE_RCR_PRO      0x10
#define NE_RCR_MON      0x20

#define NE_TCR_LB0      0x02

// RTL8029AS 16-bit memory layout, commonly used by QEMU ne2k_pci.
#define NE_TX_START     0x40
#define NE_RX_START     0x46
#define NE_RX_FIRST     (NE_RX_START + 1)
#define NE_RX_STOP      0x80

#define NE_PAGE_SIZE    256
#define NE_ETH_MIN      60
#define NE_ETH_MAX      1518


typedef struct ne2000_device {
    uint16_t io_base;
    uint8_t mac[6];
    uint8_t rx_next;
    volatile int tx_busy;
    volatile int initialized;
    volatile int running;
    volatile uint32_t rx_packets, tx_packets;
    volatile uint32_t rx_errors, tx_errors, rx_dropped;
} ne2000_device_t;

ne2000_device_t ne_device;

#define NE_DMA_TIMEOUT 1000000u

static uint16_t port(uint8_t reg) {
    return (uint16_t)(ne_device.io_base + reg);
}

uint8_t ne2000_read_reg(uint8_t reg) {
    return port_read8(port(reg));
}

void ne2000_write_reg(uint8_t reg, uint8_t value) {
    port_write8(port(reg), value);
}

void ne2000_hw_reset() {
    uint8_t v = port_read8(port(NE_REG_RESET));
    port_write8(port(NE_REG_RESET), v);
    for (volatile uint32_t i = 0; i < 100000; i++);
    ne2000_write_reg(NE_REG_ISR, 0xFF);
}

static int wait_rdc() {
    for (uint32_t i = 0; i < NE_DMA_TIMEOUT; i++) {
        if (ne2000_read_reg(NE_REG_ISR) & NE_ISR_RDC) {
            ne2000_write_reg(NE_REG_ISR, NE_ISR_RDC);
            return 0;
        }
    }
    return -1;
}

/* Caller must hold the DMA lock for the entire transfer. */
static void dma_start(uint16_t addr, uint16_t len, uint8_t direction) {
    ne2000_write_reg(NE_REG_CR, NE_CR_STA | NE_CR_RD2 | NE_CR_PAGE0);
    ne2000_write_reg(NE_REG_ISR, NE_ISR_RDC);
    ne2000_write_reg(NE_REG_RSAR0, (uint8_t)addr);
    ne2000_write_reg(NE_REG_RSAR1, (uint8_t)(addr >> 8));
    ne2000_write_reg(NE_REG_RBCR0, (uint8_t)len);
    ne2000_write_reg(NE_REG_RBCR1, (uint8_t)(len >> 8));
    ne2000_write_reg(NE_REG_CR, NE_CR_STA | direction | NE_CR_PAGE0);
}

int ne2000_dma_read(uint16_t addr, void *buffer, uint16_t len) {
    if (!buffer || !len)
        return -1;

    ne_irq_flags_t flags = irq_save_disable();
    dma_start(addr, len, NE_CR_RD0);
    insw(port(NE_REG_DATA), buffer, ((uint32_t)len + 1) / 2);
    int rc = wait_rdc();
    irq_restore(flags);
    return rc;
}

int ne2000_dma_write(uint16_t addr, const void *buffer, uint16_t len) {
    if (!buffer || !len || len > NE_ETH_MAX)
        return -1;

    // Word-aligned bounce buffer; pad the final odd byte.
    uint16_t bounce[(NE_ETH_MAX + 1) / 2];
    const uint8_t *src = (const uint8_t *) buffer;
    uint8_t *dst = (uint8_t *) bounce;

    for (uint16_t i = 0; i < len; ++i)
        dst[i] = src[i];

    if (len & 1)
        dst[len] = 0;

    ne_irq_flags_t flags = irq_save_disable();
    dma_start(addr, len, NE_CR_RD1);
    outsw(port(NE_REG_DATA), bounce, ((uint32_t)len + 1) / 2);
    int rc = wait_rdc();
    irq_restore(flags);

    return rc;
}

int ne2000_hw_init() {
    kprintf("[NE2000] Reset and initialize DP8390\n");
    ne2000_hw_reset();

    ne2000_write_reg(NE_REG_CR, NE_CR_STP | NE_CR_RD2 | NE_CR_PAGE0);
    ne2000_write_reg(NE_REG_IMR, 0);
    ne2000_write_reg(NE_REG_DCR, NE_DCR_WTS | NE_DCR_FT0);
    ne2000_write_reg(NE_REG_RBCR0, 0);
    ne2000_write_reg(NE_REG_RBCR1, 0);
    ne2000_write_reg(NE_REG_RCR, NE_RCR_MON);
    ne2000_write_reg(NE_REG_TCR, NE_TCR_LB0);
    ne2000_write_reg(NE_REG_PSTART, NE_RX_START);
    ne2000_write_reg(NE_REG_PSTOP, NE_RX_STOP);
    ne2000_write_reg(NE_REG_BNRY, NE_RX_START);

    // Read 32-byte PROM; 16-bit NE cards repeat each PROM byte.
    uint8_t prom[32];
    if (ne2000_dma_read(0, prom, sizeof(prom)) != 0) {
        kprintf("[NE2000] PROM read failed\n");
        return -1;
    }

    for (int i = 0; i < 6; ++i)
        ne_device.mac[i] = prom[i * 2];

    ne2000_write_reg(NE_REG_CR, NE_CR_STP | NE_CR_RD2 | NE_CR_PAGE1);
    for (int i = 0; i < 6; ++i)
        ne2000_write_reg(NE_REG_PAR0 + i, ne_device.mac[i]);
    ne2000_write_reg(NE_REG_CURR, NE_RX_FIRST);
    for (int i = 0; i < 8; ++i)
        ne2000_write_reg(NE_REG_MAR0 + i, 0);

    ne2000_write_reg(NE_REG_CR, NE_CR_STP | NE_CR_RD2 | NE_CR_PAGE0);
    ne2000_write_reg(NE_REG_ISR, 0xFF);
    ne2000_write_reg(NE_REG_RCR, NE_RCR_AB);
    ne2000_write_reg(NE_REG_TCR, 0);
    ne2000_write_reg(NE_REG_BNRY, NE_RX_START);
    ne2000_write_reg(NE_REG_CR, NE_CR_STA | NE_CR_RD2 | NE_CR_PAGE0);

    ne_device.rx_next = NE_RX_FIRST;
    ne_device.tx_busy = 0;
    ne_device.running = 1;
    ne_device.initialized = 1;

    kprintf("[NE2000] MAC %x:%x:%x:%x:%x:%x\n",
           ne_device.mac[0], ne_device.mac[1], ne_device.mac[2],
           ne_device.mac[3], ne_device.mac[4], ne_device.mac[5]);
    return 0;
}


static void recover_overflow() {
    /*
     * Reprise conservative : stop, vider les compteurs DMA,
     * remettre le ring dans un état connu, puis redémarrer.
     * Une implémentation production doit aussi gérer TX en cours
     * conformément à la datasheet du clone.
     */
    kprintf("[NE2000] overflow");

    ne2000_write_reg(NE_REG_CR, NE_CR_STP | NE_CR_RD2 | NE_CR_PAGE0);
    ne2000_write_reg(NE_REG_RBCR0, 0);
    ne2000_write_reg(NE_REG_RBCR1, 0);
    ne2000_write_reg(NE_REG_TCR, NE_TCR_LB0);

    ne2000_write_reg(NE_REG_BNRY, NE_RX_START);
    ne2000_write_reg(NE_REG_CR, NE_CR_STP | NE_CR_RD2 | NE_CR_PAGE1);
    ne2000_write_reg(NE_REG_CURR, NE_RX_FIRST);
    ne2000_write_reg(NE_REG_CR, NE_CR_STP | NE_CR_RD2 | NE_CR_PAGE0);

    ne_device.rx_next = NE_RX_FIRST;
    ne2000_write_reg(NE_REG_TCR, 0);
    ne2000_write_reg(NE_REG_RCR, NE_RCR_AB);
    ne2000_write_reg(NE_REG_CR, NE_CR_STA | NE_CR_RD2 | NE_CR_PAGE0);
}


int ne2000_send(const void *packet, uint16_t length) {
    uint8_t padded[NE_ETH_MIN];

    if (!packet || length > NE_ETH_MAX)
        return -1;

    if (length < NE_ETH_MIN) {
        mem_copy(padded, packet, length);

        mem_set(padded + length, 0, NE_ETH_MIN - length);

        packet = padded;
        length = NE_ETH_MIN;
    }

    ne_irq_flags_t flags = irq_save_disable();
    if (ne_device.tx_busy) {
        irq_restore(flags);
        return -1;
    }

    ne_device.tx_busy = 1;
    irq_restore(flags);

    if (ne2000_dma_write(NE_TX_START * NE_PAGE_SIZE, packet, length)) {
        flags = irq_save_disable();
        ne_device.tx_busy = 0;
        ne_device.tx_errors++;
        irq_restore(flags);
        return -1;
    }

    ne2000_write_reg(NE_REG_TPSR, NE_TX_START);
    ne2000_write_reg(NE_REG_TBCR0, (uint8_t) length);
    ne2000_write_reg(NE_REG_TBCR1, (uint8_t) (length >> 8));
    ne2000_write_reg(NE_REG_CR, NE_CR_STA | NE_CR_TXP | NE_CR_RD2 | NE_CR_PAGE0);

    return 0;
}


typedef struct __attribute__((packed)) {
    uint8_t status;
    uint8_t next;
    uint16_t count;
} ne_rx_header_t;

static int valid_page(uint8_t p) {
    return p >= NE_RX_START && p < NE_RX_STOP;
}

static uint8_t get_curr() {
    ne2000_write_reg(NE_REG_CR, NE_CR_STA | NE_CR_RD2 | NE_CR_PAGE1);
    uint8_t curr = ne2000_read_reg(NE_REG_CURR);
    ne2000_write_reg(NE_REG_CR, NE_CR_STA | NE_CR_RD2 | NE_CR_PAGE0);
    return curr;
}

// Read across the end of the receive ring.
static int ring_read(uint16_t addr, void *buffer, uint16_t len) {
    uint8_t *dst = (uint8_t *)buffer;
    const uint16_t start = NE_RX_START * NE_PAGE_SIZE;
    const uint16_t end = NE_RX_STOP * NE_PAGE_SIZE;

    while (len) {
        if (addr < start || addr >= end)
            return -1;

        uint16_t chunk = (uint16_t)(end - addr);
        if (chunk > len)
            chunk = len;

        if (ne2000_dma_read(addr, dst, chunk) != 0)
            return -1;

        addr = (uint16_t)(addr + chunk);
        dst += chunk;
        len = (uint16_t)(len - chunk);
        if (addr == end)
            addr = start;
    }

    return 0;
}

void ne2000_receive_packets() {
    uint8_t packet[NE_ETH_MAX];
    if (!ne_device.running)
        return;

    uint8_t curr = get_curr();
    if (!valid_page(curr)) {
        ne_device.rx_errors++;
        return;
    }

    while (ne_device.rx_next != curr) {
        ne_rx_header_t h;
        uint16_t addr = (uint16_t)(ne_device.rx_next * NE_PAGE_SIZE);

        if (ring_read(addr, &h, sizeof(h)) != 0) {
            ne_device.rx_errors++;
            break;
        }

        // count includes the 4-byte CRC; Ethernet frame excludes it.
        if (!valid_page(h.next) || h.count < 64 ||
            h.count > NE_ETH_MAX + 4) {
            ne_device.rx_errors++;
            break;
        }

        uint16_t len = (uint16_t)(h.count - 4);
        uint16_t data_addr = (uint16_t)(addr + sizeof(h));

        if (h.status & 0x01) {
            if (ring_read(data_addr, packet, len) == 0) {
                ne_device.rx_packets++;
                eth_recv_packet(packet, len);
            } else {
                ne_device.rx_errors++;
            }
        } else {
            ne_device.rx_errors++;
            ne_device.rx_dropped++;
        }

        ne_device.rx_next = h.next;
        uint8_t boundary = (ne_device.rx_next == NE_RX_START)
                         ? (uint8_t)(NE_RX_STOP - 1)
                         : (uint8_t)(ne_device.rx_next - 1);
        ne2000_write_reg(NE_REG_BNRY, boundary);
        curr = get_curr();
        if (!valid_page(curr)) {
            ne_device.rx_errors++;
            break;
        }
    }
}

void ne2000_interrupt(registers_t *regs) {
    if (!ne_device.initialized) {
        return;
    }

    for (unsigned int n = 0; n < 32; ++n) {
        uint8_t isr = ne2000_read_reg(NE_REG_ISR);
        uint8_t pending = (uint8_t)(isr &
            (NE_ISR_PRX | NE_ISR_PTX | NE_ISR_RXE | NE_ISR_TXE |
             NE_ISR_OVW | NE_ISR_CNT));

        if (!pending)
            break;

        /* W1C: acknowledge only the bits observed. */
        ne2000_write_reg(NE_REG_ISR, pending);

        if (pending & NE_ISR_PRX)
            ne2000_receive_packets();

        if (pending & NE_ISR_PTX) {
            ne_irq_flags_t f = irq_save_disable();
            ne_device.tx_packets++;
            ne_device.tx_busy = 0;
            irq_restore(f);
        }

        if (pending & NE_ISR_TXE) {
            ne_irq_flags_t f = irq_save_disable();
            ne_device.tx_errors++;
            ne_device.tx_busy = 0;
            irq_restore(f);
        }

        if (pending & NE_ISR_RXE)
            ne_device.rx_errors++;

        if (pending & NE_ISR_OVW) {
            ne_device.rx_errors++;
            recover_overflow();
        }

        /* CNT: les compteurs tally matériels peuvent être lus ici. */
    }
}

int __init(void) {
    pci_device_t *pci = pci_find_array((pci_findme_t[]) {
            {0x10EC, 0x8029},
            {0x1050, 0x0940},
    }, 2);

    if (pci == NULL)
        return 2;

    // Enable PCI I/O space. Bus mastering is not used.
    uint32_t cmd = pci_read_config(pci, 0x04);
    pci_write_config_u16(pci, 0x04, (uint16_t)((cmd & 0xFFFF) | 0x0001));

    ne_device.io_base = pci->bar[0] & 0xFFFC;

    kprintf("[NE2000] PCI %x:%x IO=%x IRQ=%d\n",
            pci->vendor_id, pci->device_id, ne_device.io_base, pci->interrupt_line);

    // Install the IRQ route before enabling device interrupts.
    interrupt_register_handler(pci->interrupt_line + 32, ne2000_interrupt);

    if (ne2000_hw_init() != 0)
        return -1;

    eth_register_nic(ne2000_send, ne_device.mac);

    ne2000_write_reg(NE_REG_IMR,
        NE_IMR_PRXE | NE_IMR_PTXE | NE_IMR_RXEE |
        NE_IMR_TXEE | NE_IMR_OVWE | NE_IMR_CNTE);

    return 0;
}

void *__module_func_array[] = {
    (void *) 0xF3A3C4D4, // magic
};
