/*
 * genesisOS - RTL8139 Network Driver
 * Полная реализация драйвера сетевой карты Realtek RTL8139
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"


/* ---- I/O порты (без внешних заголовков) ---- */
/* FIX: inline outb/outw/outl/inb/inw/inl removed - already defined in genesis.h */
static void rtl_memset(void *s, int c, size_t n){
    u8 *p = s; while(n--) *p++ = (u8)c; }
static void rtl_memcpy(void *d, const void *s, size_t n){
    u8 *dp=(u8*)d; const u8 *sp=(const u8*)s; while(n--)*dp++=*sp++; }

/* ---- Регистры RTL8139 ---- */
#define RTL_IDR0    0x00
#define RTL_MAR0    0x08
#define RTL_TSD0    0x10
#define RTL_TSAD0   0x20
#define RTL_RBSTART 0x30
#define RTL_CR      0x37
#define RTL_CAPR    0x38
#define RTL_IMR     0x3C
#define RTL_ISR     0x3E
#define RTL_TCR     0x40
#define RTL_RCR     0x44
#define RTL_9346CR  0x50
#define RTL_CONFIG1 0x52
#define RTL_MSR     0x58

#define CR_RST  0x10
#define CR_RE   0x08
#define CR_TE   0x04
#define CR_BUFE 0x01

#define INT_ROK 0x0001
#define INT_TOK 0x0004
#define INT_RER 0x0002
#define INT_TER 0x0008

#define RCR_APM        (1u<<1)
#define RCR_AB         (1u<<3)
#define RCR_AM         (1u<<2)
#define RCR_WRAP       (1u<<7)
#define RCR_MXDMA_UNLIM (7u<<8)
#define RCR_RBLEN_32K  (0u<<11)

/* ---- DMA буферы ---- */
#define RX_BUF_SIZE (32*1024 + 16 + 1500)
#define TX_BUF_SIZE 1536
#define TX_BUFS     4

static u8  rx_buf[RX_BUF_SIZE]          __attribute__((aligned(4)));
static u8  tx_buf[TX_BUFS][TX_BUF_SIZE] __attribute__((aligned(4)));

static u16  rtl_iobase  = 0;
static u8   rtl_mac[6]  = {0};
static bool rtl_ready   = false;
static u32  tx_cur      = 0;
static u32  rx_read_ptr = 0;

static void (*rx_callback)(const u8 *data, u16 len) = NULL;

/* ---- PCI: поиск RTL8139 ---- */
#define PCI_ADDR 0xCF8
#define PCI_DATA 0xCFC

static u32 pci_rd(u8 bus, u8 slot, u8 func, u8 off) {
    outl(PCI_ADDR, (1u<<31)|((u32)bus<<16)|((u32)slot<<11)|((u32)func<<8)|(off&0xFC));
    return inl(PCI_DATA);
}
static void pci_wr(u8 bus, u8 slot, u8 func, u8 off, u32 v) {
    outl(PCI_ADDR, (1u<<31)|((u32)bus<<16)|((u32)slot<<11)|((u32)func<<8)|(off&0xFC));
    outl(PCI_DATA, v);
}

static u16 rtl_find_pci(void) {
    for (u8 bus = 0; bus < 8; bus++)
        for (u8 slot = 0; slot < 32; slot++) {
            u32 id = pci_rd(bus, slot, 0, 0);
            if ((id & 0xFFFF) == 0x10EC && (id >> 16) == 0x8139) {
                pci_wr(bus, slot, 0, 0x04, pci_rd(bus, slot, 0, 0x04) | 0x05);
                u32 bar0 = pci_rd(bus, slot, 0, 0x10);
                if (bar0 & 1) return (u16)(bar0 & 0xFFFC);
            }
        }
    return 0;
}

/* ---- Сброс чипа ---- */
static void rtl_reset(void) {
    outb(rtl_iobase + RTL_CR, CR_RST);
    for (int i = 0; i < 1000; i++) {
        if (!(inb(rtl_iobase + RTL_CR) & CR_RST)) break;
        for (volatile int d = 0; d < 1000; d++);
    }
}

/* ---- Отправка пакета ---- */
bool rtl8139_send(const void *data, u16 len) {
    if (!rtl_ready || len == 0 || len > TX_BUF_SIZE) return false;
    u32 slot = tx_cur & 3;
    rtl_memcpy(tx_buf[slot], data, len);
    outl(rtl_iobase + RTL_TSAD0 + slot * 4, (u32)(uintptr_t)tx_buf[slot]);
    outl(rtl_iobase + RTL_TSD0  + slot * 4, (u32)len & 0x1FFF);
    tx_cur++;
    return true;
}

/* ---- Опрос RX (polling) ---- */
void rtl8139_poll(void) {
    if (!rtl_ready) return;
    while (!(inb(rtl_iobase + RTL_CR) & CR_BUFE)) {
        u8  *hdr     = rx_buf + rx_read_ptr;
        u16  status  = *(u16 *)(hdr + 0);
        u16  pkt_len = *(u16 *)(hdr + 2);
        if (!(status & 0x0001) || pkt_len < 4 || pkt_len > 1520) break;
        u16 dlen = pkt_len - 4;
        if (rx_callback && dlen > 0)
            rx_callback(hdr + 4, dlen);
        rx_read_ptr = (rx_read_ptr + 4 + pkt_len + 3) & ~3u;
        rx_read_ptr %= (32 * 1024);
        outw(rtl_iobase + RTL_CAPR, (u16)(rx_read_ptr - 16));
    }
    outw(rtl_iobase + RTL_ISR, inw(rtl_iobase + RTL_ISR));
}

/* ---- Инициализация ---- */
void rtl8139_init(void) {
    rtl_ready  = false;
    rtl_iobase = rtl_find_pci();
    if (!rtl_iobase) return;

    outb(rtl_iobase + RTL_CONFIG1, 0x00);  /* Power on */
    rtl_reset();
    outb(rtl_iobase + RTL_9346CR, 0xC0);  /* Unlock */
    outw(rtl_iobase + RTL_IMR, 0x0000);
    outw(rtl_iobase + RTL_ISR, 0xFFFF);

    for (int i = 0; i < 6; i++)
        rtl_mac[i] = inb(rtl_iobase + RTL_IDR0 + i);

    rtl_memset(rx_buf, 0, sizeof(rx_buf));
    rx_read_ptr = 0;
    outl(rtl_iobase + RTL_RBSTART, (u32)(uintptr_t)rx_buf);

    outl(rtl_iobase + RTL_MAR0,     0xFFFFFFFF);
    outl(rtl_iobase + RTL_MAR0 + 4, 0xFFFFFFFF);

    outl(rtl_iobase + RTL_RCR,
         RCR_APM | RCR_AB | RCR_AM | RCR_WRAP | RCR_MXDMA_UNLIM | RCR_RBLEN_32K);
    outl(rtl_iobase + RTL_TCR, (3u << 8) | (6u << 24));
    outb(rtl_iobase + RTL_CR, CR_RE | CR_TE);
    outb(rtl_iobase + RTL_9346CR, 0x00);  /* Lock */
    outw(rtl_iobase + RTL_IMR, INT_ROK | INT_TOK | INT_RER | INT_TER);

    rtl_ready = true;
}

bool rtl8139_ready(void) { return rtl_ready; }

void rtl8139_get_mac(u8 *out) {
    for (int i = 0; i < 6; i++) out[i] = rtl_mac[i];
}

void rtl8139_set_rx_callback(void (*cb)(const u8 *data, u16 len)) {
    rx_callback = cb;
}

bool rtl8139_link_up(void) {
    if (!rtl_ready) return false;
    return (inb(rtl_iobase + RTL_MSR) & 0x04) != 0;
}

/* ---- Wrapper для совместимости с kernel.c ---- */
extern void net_set_ready(bool v, const u8 mac[6]);

/* Функция вызывается из kernel_main */
bool rtl8139_init_net(void) {
    rtl8139_init();
    if (rtl_ready) {
        net_set_ready(true, rtl_mac);
        return true;
    }
    return false;
}
