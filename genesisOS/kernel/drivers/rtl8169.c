/*
 * genesisOS v6.0 — Realtek RTL8169/8111/8168/8118 Gigabit Driver
 *
 * Покрывает ОГРОМНЫЙ процент реальных ПК и ноутбуков:
 *   RTL8169     — классика, встречается везде
 *   RTL8168/8111— гигабитный, на 90% бюджетных ноутбуков и материнских плат
 *   RTL8118     — последний вариант
 *   + все sub-ревизии A/B/C/D/E/F/G/H
 *
 * Device IDs: 0x8168, 0x8169, 0x8136, 0x8161, 0x8167, 0x8125, 0x3000
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"


/* ---- I/O helpers ---- */
/* FIX: inline outb/outw/outl/inb/inw/inl removed - already defined in genesis.h */
static void rtl_memset(void*s,int c,size_t n){u8*p=s;while(n--)*p++=(u8)c;}
static void rtl_memcpy(void*d,const void*s,size_t n){u8*dp=d;const u8*sp=s;while(n--)*dp++=*sp++;}

/* ---- PCI ---- */
#define PCI_ADDR 0xCF8
#define PCI_DATA 0xCFC
static u32 pci_rd(u8 bus,u8 sl,u8 fn,u8 off){
    outl(PCI_ADDR,(1u<<31)|((u32)bus<<16)|((u32)sl<<11)|((u32)fn<<8)|(off&0xFC));
    return inl(PCI_DATA);}
static void pci_wr(u8 bus,u8 sl,u8 fn,u8 off,u32 v){
    outl(PCI_ADDR,(1u<<31)|((u32)bus<<16)|((u32)sl<<11)|((u32)fn<<8)|(off&0xFC));
    outl(PCI_DATA,v);}

/* ---- Realtek vendor / device IDs ---- */
#define REALTEK_VENDOR  0x10EC

typedef struct { u16 did; const char *name; } rtl_id_t;
static const rtl_id_t rtl_devids[] = {
    {0x8169, "RTL8169"},
    {0x8168, "RTL8168/8111"},
    {0x8161, "RTL8161"},
    {0x8136, "RTL8136/8101E (Fast Ethernet)"},
    {0x8167, "RTL8167"},
    {0x8125, "RTL8125 2.5GbE"},
    {0x8162, "RTL8162"},
    {0x3000, "Killer E3000 (RTL8125)"},
    {0x0000, NULL}
};

/* ---- RTL8169 регистры ---- */
#define RTL_IDR0     0x00   /* MAC адрес (6 байт) */
#define RTL_MAR0     0x08   /* Multicast filter */
#define RTL_DTCCR    0x10   /* Dump Tally Counter Command */
#define RTL_TNPDS    0x20   /* TX Normal Priority Desc Start (64-bit) */
#define RTL_THPDS    0x28   /* TX High Priority Desc Start */
#define RTL_CR       0x37   /* Command Register */
#define RTL_TPPOLL   0x38   /* TX Polling */
#define RTL_IMR      0x3C   /* Interrupt Mask */
#define RTL_ISR      0x3E   /* Interrupt Status */
#define RTL_TCR      0x40   /* TX Config */
#define RTL_RCR      0x44   /* RX Config */
#define RTL_TCTR     0x48   /* Timer Count */
#define RTL_MPC      0x4C   /* Missed Packet Counter */
#define RTL_9346CR   0x50   /* 93C46 Command */
#define RTL_CONFIG0  0x51
#define RTL_CONFIG1  0x52
#define RTL_CONFIG2  0x53
#define RTL_CONFIG3  0x54
#define RTL_CONFIG4  0x55
#define RTL_CONFIG5  0x56
#define RTL_TIMERINT 0x58   /* Timer Interrupt */
#define RTL_PHYAR    0x60   /* PHY Access */
#define RTL_PHYSR    0x6C   /* PHY Status */
#define RTL_RDSAR    0xE4   /* RX Desc Start Address (64-bit) */
#define RTL_MTPS     0xEC   /* Max TX Packet Size */
#define RTL_C_PLUS   0xE0   /* C+ Command */

/* CR bits */
#define RTL_CR_RST   0x10
#define RTL_CR_RE    0x08
#define RTL_CR_TE    0x04

/* ISR/IMR bits */
#define RTL_INT_ROK  0x0001   /* RX OK */
#define RTL_INT_TOK  0x0004   /* TX OK */
#define RTL_INT_RER  0x0002   /* RX Error */
#define RTL_INT_TER  0x0008   /* TX Error */
#define RTL_INT_SERR 0x8000   /* System Error */

/* TCR bits */
#define RTL_TCR_IFG  0x03000000u  /* Interframe Gap */
#define RTL_TCR_MXDMA (7<<8)

/* RCR bits */
#define RTL_RCR_AAP  0x01   /* Accept All Packets (промискуитетный) */
#define RTL_RCR_APM  0x02   /* Accept Physical Match */
#define RTL_RCR_AM   0x04   /* Accept Multicast */
#define RTL_RCR_AB   0x08   /* Accept Broadcast */
#define RTL_RCR_MXDMA (7<<8)
#define RTL_RCR_RXFTH (7<<13)  /* RX FIFO Threshold */

/* ---- Дескрипторы (RTL8169 использует кольцо дескрипторов) ---- */
#define RTL_RX_RING  64
#define RTL_TX_RING  64
#define RTL_BUF_SIZE 1536   /* MTU 1500 + заголовки */

typedef struct __attribute__((packed,aligned(16))) {
    u32 flags;   /* OWN=31, EOR=30, FS=29, LS=28, размер=13:0 */
    u32 vlan;
    u64 addr;    /* физический адрес буфера */
} rtl_desc_t;

#define RTL_DESC_OWN  (1u<<31)
#define RTL_DESC_EOR  (1u<<30)  /* End Of Ring */
#define RTL_DESC_FS   (1u<<29)  /* First Segment */
#define RTL_DESC_LS   (1u<<28)  /* Last Segment */
#define RTL_DESC_SIZE_MASK 0x3FFF

/* Выровненные буферы (4096 гранулярность для физического адреса) */
static u8  __attribute__((aligned(4096))) rx_bufs[RTL_RX_RING][RTL_BUF_SIZE];
static u8  __attribute__((aligned(4096))) tx_bufs[RTL_TX_RING][RTL_BUF_SIZE];
static rtl_desc_t __attribute__((aligned(256))) rx_ring[RTL_RX_RING];
static rtl_desc_t __attribute__((aligned(256))) tx_ring[RTL_TX_RING];

/* ---- Состояние драйвера ---- */
static u16  rtl_iobase = 0;
static u8   rtl_bus, rtl_dev, rtl_fn;
static bool rtl8169_ready_flag = false;
static u8   rtl_mac[6];
static u32  rx_cur = 0;
static u32  tx_cur = 0;
static u32  tx_dirty = 0;
static void (*rtl8169_rx_cb)(const u8*, u16) = NULL;
static char rtl_chip_name[32];

/* ---- Задержка ---- */
static void rtl_udelay(u32 us) {
    for(volatile u32 i=0;i<us*100;i++) __asm__ volatile("pause");
}

/* ---- PHY чтение/запись ---- */
static u16 rtl_phy_read(u8 reg) {
    u32 val = (u32)reg << 16;
    /* Запись запроса чтения */
    *(volatile u32*)(uintptr_t)(rtl_iobase+RTL_PHYAR) = val;
    rtl_udelay(100);
    for(int i=0;i<2000;i++){
        u32 r = *(volatile u32*)(uintptr_t)(rtl_iobase+RTL_PHYAR);
        if(r & 0x80000000u) return (u16)(r & 0xFFFF);
        rtl_udelay(10);
    }
    return 0xFFFF;
}

static void rtl_phy_write(u8 reg, u16 val) {
    u32 cmd = 0x80000000u | ((u32)reg << 16) | val;
    *(volatile u32*)(uintptr_t)(rtl_iobase+RTL_PHYAR) = cmd;
    rtl_udelay(100);
    for(int i=0;i<2000;i++){
        if(!(*(volatile u32*)(uintptr_t)(rtl_iobase+RTL_PHYAR) & 0x80000000u)) break;
        rtl_udelay(10);
    }
}

/* ---- Инициализация PHY (1Gbps, auto-negotiation) ---- */
static void rtl_phy_init(void) {
    /* Сброс PHY */
    rtl_phy_write(0, rtl_phy_read(0) | 0x8000);
    rtl_udelay(10000);
    /* Auto-negotiation: 10/100/1000 full/half duplex */
    rtl_phy_write(4,  0x05E1);  /* Advertise 10/100 full+half */
    rtl_phy_write(9,  0x0300);  /* Advertise 1000Base-T */
    rtl_phy_write(0,  0x1200);  /* Enable auto-neg, restart */
    rtl_udelay(5000);
}

/* ---- PCI поиск ---- */
static bool rtl8169_pci_find(void) {
    for(u32 bus=0;bus<4;bus++)
        for(u32 dev=0;dev<32;dev++){
            u32 id=pci_rd((u8)bus,(u8)dev,0,0);
            if((id&0xFFFF)==0xFFFF) continue;
            u16 vid=(u16)(id&0xFFFF);
            u16 did=(u16)(id>>16);
            if(vid != REALTEK_VENDOR) continue;
            for(int i=0;rtl_devids[i].did;i++){
                if(did == rtl_devids[i].did){
                    rtl_bus=(u8)bus; rtl_dev=(u8)dev; rtl_fn=0;
                    /* BAR0 = IO base */
                    u32 bar0=pci_rd((u8)bus,(u8)dev,0,0x10);
                    if(bar0&1) rtl_iobase=(u16)(bar0&0xFFFC);
                    else       rtl_iobase=0xC000; /* fallback */
                    /* Bus Master + I/O + MMIO enable */
                    u32 cmd=pci_rd((u8)bus,(u8)dev,0,0x04);
                    pci_wr((u8)bus,(u8)dev,0,0x04,cmd|0x07);
                    u32 nl=0;
                    const char*n=rtl_devids[i].name;
                    while(n[nl]&&nl<31)nl++;
                    rtl_memcpy(rtl_chip_name,n,nl); rtl_chip_name[nl]=0;
                    return true;
                }
            }
        }
    return false;
}

/* ---- Инициализация RX дескрипторов ---- */
static void rtl_init_rx_ring(void) {
    for(u32 i=0;i<RTL_RX_RING;i++){
        rx_ring[i].addr  = (u64)(uintptr_t)rx_bufs[i];
        rx_ring[i].vlan  = 0;
        rx_ring[i].flags = RTL_DESC_OWN | RTL_BUF_SIZE;
    }
    /* Последний дескриптор — EOR */
    rx_ring[RTL_RX_RING-1].flags |= RTL_DESC_EOR;
}

/* ---- Инициализация TX дескрипторов ---- */
static void rtl_init_tx_ring(void) {
    for(u32 i=0;i<RTL_TX_RING;i++){
        tx_ring[i].addr  = (u64)(uintptr_t)tx_bufs[i];
        tx_ring[i].vlan  = 0;
        tx_ring[i].flags = 0; /* CPU owned, пустые */
    }
    tx_ring[RTL_TX_RING-1].flags |= RTL_DESC_EOR;
}

/* ---- Запись 32-bit в регистр через IO порт ---- */
static inline void rtl_w32(u8 reg, u32 v){ outl(rtl_iobase+reg, v); }
static inline void rtl_w16(u8 reg, u16 v){ outw(rtl_iobase+reg, v); }
static inline void rtl_w8 (u8 reg, u8  v){ outb(rtl_iobase+reg, v); }
static inline u32  rtl_r32(u8 reg){ return inl(rtl_iobase+reg); }
static inline u16  rtl_r16(u8 reg){ return inw(rtl_iobase+reg); }
static inline u8   rtl_r8 (u8 reg){ return inb(rtl_iobase+reg); }

/* ---- Главная инициализация ---- */
bool rtl8169_init(void) {
    if(!rtl8169_pci_find()) return false;
    if(!rtl_iobase)         return false;

    /* Разблокируем конфиг-регистры */
    rtl_w8(RTL_9346CR, 0xC0);  /* Unlock */

    /* Сброс */
    rtl_w8(RTL_CR, RTL_CR_RST);
    for(int i=0;i<1000;i++){
        rtl_udelay(100);
        if(!(rtl_r8(RTL_CR) & RTL_CR_RST)) break;
    }

    /* Читаем MAC */
    for(int i=0;i<6;i++) rtl_mac[i]=inb((u16)(rtl_iobase+RTL_IDR0+i));

    /* TX config */
    rtl_w32(RTL_TCR, RTL_TCR_IFG | RTL_TCR_MXDMA | 0x03000700u);

    /* RX config: Accept Unicast + Broadcast, no CRC strip */
    rtl_w32(RTL_RCR, RTL_RCR_APM | RTL_RCR_AB | RTL_RCR_AM |
                     (7<<8) |  /* DMA burst 1024 bytes */
                     (7<<13)); /* RX FIFO threshold: no threshold */

    /* Инициализируем кольца */
    rtl_init_rx_ring();
    rtl_init_tx_ring();

    /* Сообщаем карте адреса дескрипторов */
    /* TX Normal Priority */
    rtl_w32(RTL_TNPDS,   (u32)(uintptr_t)tx_ring);
    rtl_w32(RTL_TNPDS+4, 0);
    /* RX */
    rtl_w32(RTL_RDSAR,   (u32)(uintptr_t)rx_ring);
    rtl_w32(RTL_RDSAR+4, 0);

    /* Max TX packet size (в единицах 128 байт) */
    rtl_w8(RTL_MTPS, 0x3B); /* 0x3B * 128 = 7552, > MTU 1500 */

    /* C+ mode */
    rtl_w16(RTL_C_PLUS, 0x200B); /* PCI multiple read, checksums */

    /* Включаем TX+RX */
    rtl_w8(RTL_CR, RTL_CR_TE | RTL_CR_RE);

    /* IMR: маскируем только ROK и TOK, системные ошибки */
    rtl_w16(RTL_IMR, RTL_INT_ROK | RTL_INT_TOK | RTL_INT_RER | RTL_INT_SERR);

    /* Блокируем конфиг-регистры обратно */
    rtl_w8(RTL_9346CR, 0x00);  /* Lock */

    /* Инициализируем PHY */
    rtl_phy_init();

    rx_cur=0; tx_cur=0; tx_dirty=0;
    rtl8169_ready_flag = true;
    return true;
}

/* ---- Отправка пакета ---- */
bool rtl8169_send(const void *data, u16 len) {
    if(!rtl8169_ready_flag || !data || len>1514) return false;

    /* Ждём свободного дескриптора (не owned карточкой) */
    u32 attempts=0;
    while(tx_ring[tx_cur].flags & RTL_DESC_OWN){
        rtl_udelay(10);
        if(++attempts>10000) return false;
    }

    /* Копируем данные в буфер */
    rtl_memcpy(tx_bufs[tx_cur], data, len);

    /* EOR нужно сохранить если это последний дескриптор */
    u32 eor = tx_ring[tx_cur].flags & RTL_DESC_EOR;

    /* Устанавливаем флаги: OWN + FS + LS + размер */
    tx_ring[tx_cur].flags = RTL_DESC_OWN | RTL_DESC_FS | RTL_DESC_LS |
                            eor | (u32)len;
    tx_ring[tx_cur].addr  = (u64)(uintptr_t)tx_bufs[tx_cur];

    /* Сообщаем карте о новом пакете */
    rtl_w8(RTL_TPPOLL, 0x40); /* Polling TX Normal Priority */

    tx_cur = (tx_cur+1) % RTL_TX_RING;
    return true;
}

/* ---- Polling RX ---- */
void rtl8169_poll(void) {
    if(!rtl8169_ready_flag) return;

    /* Очищаем прерывания */
    u16 isr = rtl_r16(RTL_ISR);
    if(isr) rtl_w16(RTL_ISR, isr);

    /* Обрабатываем все готовые RX пакеты */
    for(;;){
        u32 flags = rx_ring[rx_cur].flags;
        if(flags & RTL_DESC_OWN) break;  /* Карта ещё не записала */

        u16 plen = (u16)(flags & RTL_DESC_SIZE_MASK);
        if(plen >= 4) plen -= 4;  /* убираем CRC */

        if(rtl8169_rx_cb && plen >= 14 && plen <= 1514){
            rtl8169_rx_cb(rx_bufs[rx_cur], plen);
        }

        /* Возвращаем дескриптор карте */
        u32 eor = rx_ring[rx_cur].flags & RTL_DESC_EOR;
        rx_ring[rx_cur].flags = RTL_DESC_OWN | RTL_BUF_SIZE | eor;
        rx_ring[rx_cur].addr  = (u64)(uintptr_t)rx_bufs[rx_cur];

        rx_cur = (rx_cur+1) % RTL_RX_RING;
    }
}

/* ---- Link status ---- */
bool rtl8169_link_up(void) {
    if(!rtl8169_ready_flag) return false;
    return (rtl_r8(RTL_PHYSR) & 0x02) != 0;  /* bit1 = LinkUp */
}

/* ---- Геттеры ---- */
bool rtl8169_ready(void)             { return rtl8169_ready_flag; }
void rtl8169_get_mac(u8 *out)        { rtl_memcpy(out, rtl_mac, 6); }
void rtl8169_set_rx_callback(void(*cb)(const u8*,u16)) { rtl8169_rx_cb = cb; }
const char* rtl8169_chip_name(void)  { return rtl_chip_name; }
