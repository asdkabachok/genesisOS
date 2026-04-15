/*
 * genesisOS v5.0 — Intel E1000/E1000E Network Driver
 * Поддержка Intel 82540/82541/82545/82546/82574/82579 (большинство ПК и ноутбуков)
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"


/* ---- I/O helpers ---- */
// outl removed: genesis.h
// inl removed: genesis.h
// outb removed: genesis.h

static void e1k_memset(void *s, int c, size_t n){ u8*p=s; while(n--)*p++=(u8)c; }
static void e1k_memcpy(void *d, const void *s, size_t n){
    u8*dp=d; const u8*sp=s; while(n--)*dp++=*sp++; }

/* ---- PCI ---- */
#define PCI_ADDR 0xCF8
#define PCI_DATA 0xCFC
static u32 pci_rd(u8 bus,u8 slot,u8 fn,u8 off){
    outl(PCI_ADDR,(1u<<31)|((u32)bus<<16)|((u32)slot<<11)|((u32)fn<<8)|(off&0xFC));
    return inl(PCI_DATA); }
static void pci_wr(u8 bus,u8 slot,u8 fn,u8 off,u32 v){
    outl(PCI_ADDR,(1u<<31)|((u32)bus<<16)|((u32)slot<<11)|((u32)fn<<8)|(off&0xFC));
    outl(PCI_DATA,v); }

/* ---- Известные Device IDs Intel E1000 ---- */
#define INTEL_VENDOR 0x8086
static const u16 E1000_DEVIDS[] = {
    0x100E, /* 82540EM (QEMU default) */
    0x100F, /* 82545EM Copper */
    0x1010, /* 82546EB Copper */
    0x1011, /* 82545EM Fiber */
    0x1015, /* 82540EM-A */
    0x1016, /* 82540EP-A */
    0x1017, /* 82540EP-A */
    0x1018, /* 82541EM */
    0x1019, /* 82547EI */
    0x101A, /* 82547EI-A */
    0x101D, /* 82546EB Fiber */
    0x101E, /* 82540EP */
    0x1026, /* 82545GM Copper */
    0x1027, /* 82545GM Fiber */
    0x1028, /* 82545GM SerDes */
    0x1049, /* ICH8 IGP M AMT */
    0x104A, /* ICH8 IGP M */
    0x104C, /* ICH8 IFE */
    0x104D, /* ICH8 IGP AMT */
    0x105E, /* 82571EB Copper */
    0x105F, /* 82571EB Fiber */
    0x1060, /* 82571EB SerDes */
    0x107D, /* 82572EI Copper */
    0x107E, /* 82572EI Fiber */
    0x107F, /* 82572EI */
    0x108B, /* 82573V */
    0x108C, /* 82573E */
    0x109A, /* 82573L */
    0x10B9, /* 82572EI (B2) */
    0x10BC, /* 82571EB Copper */
    0x10BD, /* ICH9 IGP AMT */
    0x10C4, /* ICH8 IFE GT */
    0x10C5, /* ICH8 IFE G */
    0x10D3, /* 82574L */
    0x10D9, /* 82571EB Quad Copper */
    0x10DA, /* 82571EB Quad Fiber */
    0x10F5, /* ICH9M */
    0x1501, /* ICH8M (GbE) */
    0x1502, /* 82579LM */
    0x1503, /* 82579V */
    0x150C, /* 82583V */
    0x1521, /* I350 Copper */
    0x1533, /* I210 Copper */
    0x153A, /* I217-LM (Haswell) */
    0x153B, /* I217-V */
    0x155A, /* I218-LM */
    0x1559, /* I218-V */
    0x156F, /* I219-LM (Skylake) */
    0x1570, /* I219-V */
    0x15B7, /* I219-LM (KabyLake) */
    0x15B8, /* I219-V */
    0x15BC, /* I219-LM (CoffeeLake) */
    0x15BD, /* I219-V */
    0x15D7, /* I219-LM (8th gen) */
    0x15D8, /* I219-V */
    0x15E3, /* I219-LM (CML) */
    0x0D4F, /* I219-LM (TGL) */
    0x0000  /* sentinel */
};

/* ---- Регистры E1000 (MMIO offset) ---- */
#define E1K_CTRL    0x0000
#define E1K_STATUS  0x0008
#define E1K_EECD    0x0010
#define E1K_EERD    0x0014
#define E1K_ICR     0x00C0
#define E1K_ITR     0x00C4
#define E1K_ICS     0x00C8
#define E1K_IMS     0x00D0
#define E1K_IMC     0x00D8
#define E1K_RCTL    0x0100
#define E1K_RDBAL   0x2800
#define E1K_RDBAH   0x2804
#define E1K_RDLEN   0x2808
#define E1K_RDH     0x2810
#define E1K_RDT     0x2818
#define E1K_TCTL    0x0400
#define E1K_TIPG    0x0410
#define E1K_TDBAL   0x3800
#define E1K_TDBAH   0x3804
#define E1K_TDLEN   0x3808
#define E1K_TDH     0x3810
#define E1K_TDT     0x3818
#define E1K_RAL0    0x5400
#define E1K_RAH0    0x5404
#define E1K_MTA     0x5200  /* Multicast Table Array */

/* CTRL bits */
#define CTRL_FD     (1u<<0)   /* Full Duplex */
#define CTRL_ASDE   (1u<<5)   /* Auto-Speed Detect Enable */
#define CTRL_SLU    (1u<<6)   /* Set Link Up */
#define CTRL_RST    (1u<<26)  /* Device Reset */

/* RCTL bits */
#define RCTL_EN     (1u<<1)
#define RCTL_SBP    (1u<<2)
#define RCTL_UPE    (1u<<3)   /* Unicast Promisc */
#define RCTL_MPE    (1u<<4)   /* Multicast Promisc */
#define RCTL_BAM    (1u<<15)  /* Broadcast Accept */
#define RCTL_BSIZE_2048 (0u<<16)
#define RCTL_SECRC  (1u<<26)  /* Strip CRC */

/* TCTL bits */
#define TCTL_EN     (1u<<1)
#define TCTL_PSP    (1u<<3)
#define TCTL_CT_SHIFT 4
#define TCTL_COLD_SHIFT 12

/* Дескрипторы RX/TX */
#define RX_DESC_COUNT  32
#define TX_DESC_COUNT  16
#define RX_BUF_SIZE    2048

typedef struct __attribute__((packed)) {
    u64 addr;
    u16 length;
    u16 checksum;
    u8  status;
    u8  errors;
    u16 special;
} e1k_rx_desc_t;

typedef struct __attribute__((packed)) {
    u64 addr;
    u16 length;
    u8  cso;
    u8  cmd;
    u8  status;
    u8  css;
    u16 special;
} e1k_tx_desc_t;

#define RX_STATUS_DD   0x01  /* Descriptor Done */
#define TX_CMD_EOP     0x01  /* End of Packet */
#define TX_CMD_IFCS    0x02  /* Insert FCS */
#define TX_CMD_RS      0x08  /* Report Status */

/* ---- Состояние драйвера ---- */
static volatile u8   *e1k_mmio  = 0;
static bool           e1k_ready = false;
static u8             e1k_mac[6];

static e1k_rx_desc_t  rx_desc[RX_DESC_COUNT] __attribute__((aligned(16)));
static e1k_tx_desc_t  tx_desc[TX_DESC_COUNT] __attribute__((aligned(16)));
static u8             rx_buf[RX_DESC_COUNT][RX_BUF_SIZE] __attribute__((aligned(16)));
static u8             tx_buf[TX_DESC_COUNT][2048]        __attribute__((aligned(16)));

static u32 rx_tail = 0;
static u32 tx_head = 0, tx_tail = 0;

static void (*e1k_rx_cb)(const u8 *data, u16 len) = NULL;

/* ---- MMIO R/W ---- */
static inline void     e1k_wr(u32 reg, u32 val){ *(volatile u32*)(e1k_mmio+reg)=val; }
static inline u32      e1k_rd(u32 reg)         { return *(volatile u32*)(e1k_mmio+reg); }

/* ---- PCI scan ---- */
static bool e1k_pci_find(u64 *mmio_out) {
    for (u8 bus=0; bus<32; bus++) {
        for (u8 slot=0; slot<32; slot++) {
            u32 id = pci_rd(bus,slot,0,0);
            if ((id&0xFFFF)!=INTEL_VENDOR) continue;
            u16 did = (u16)(id>>16);
            for (int i=0; E1000_DEVIDS[i]; i++) {
                if (E1000_DEVIDS[i]==did) {
                    /* Включаем Bus Master + Memory Space */
                    u32 cmd = pci_rd(bus,slot,0,0x04);
                    pci_wr(bus,slot,0,0x04, cmd|0x06);
                    /* BAR0 = MMIO */
                    u32 bar0 = pci_rd(bus,slot,0,0x10);
                    if (!(bar0&1)) { /* memory-mapped */
                        *mmio_out = (u64)(bar0 & 0xFFFFFFF0);
                        return true;
                    }
                    /* Попробуем BAR1 если BAR0 — I/O */
                    u32 bar1 = pci_rd(bus,slot,0,0x14);
                    if (!(bar1&1)) {
                        *mmio_out = (u64)(bar1 & 0xFFFFFFF0);
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

/* ---- Читаем MAC из EEPROM/RAL0 ---- */
static void e1k_read_mac(void) {
    /* Сначала пробуем EEPROM через EERD */
    u32 ral = e1k_rd(E1K_RAL0);
    u32 rah = e1k_rd(E1K_RAH0);
    if (rah & (1u<<31)) {  /* Valid bit */
        e1k_mac[0] = (u8)(ral      );
        e1k_mac[1] = (u8)(ral >> 8 );
        e1k_mac[2] = (u8)(ral >> 16);
        e1k_mac[3] = (u8)(ral >> 24);
        e1k_mac[4] = (u8)(rah      );
        e1k_mac[5] = (u8)(rah >> 8 );
        return;
    }
    /* Fallback: EEPROM */
    for (u8 i = 0; i < 3; i++) {
        e1k_wr(E1K_EERD, (1u) | ((u32)i << 8));
        u32 v = 0; int t = 10000;
        while (!(v & (1u<<4)) && t--) v = e1k_rd(E1K_EERD);
        u16 word = (u16)(v >> 16);
        e1k_mac[i*2]   = (u8)(word);
        e1k_mac[i*2+1] = (u8)(word >> 8);
    }
}

/* ---- Инициализация ---- */
bool e1000_init(void) {
    e1k_ready = false;
    u64 mmio_phys = 0;
    if (!e1k_pci_find(&mmio_phys)) return false;

    e1k_mmio = (volatile u8*)(uintptr_t)mmio_phys;

    /* Программный сброс */
    e1k_wr(E1K_IMC, 0xFFFFFFFF);
    e1k_wr(E1K_CTRL, e1k_rd(E1K_CTRL)|CTRL_RST);
    for (volatile int i=0;i<100000;i++);
    e1k_wr(E1K_IMC, 0xFFFFFFFF);

    /* Link up, full duplex, auto-speed */
    e1k_wr(E1K_CTRL, CTRL_FD|CTRL_ASDE|CTRL_SLU);

    /* Читаем MAC */
    e1k_read_mac();

    /* Инициализируем RX дескрипторы */
    for (int i=0;i<RX_DESC_COUNT;i++){
        e1k_memset(&rx_desc[i],0,sizeof(rx_desc[i]));
        rx_desc[i].addr   = (u64)(uintptr_t)rx_buf[i];
        rx_desc[i].status = 0;
    }
    u32 rx_phys = (u32)(uintptr_t)rx_desc;
    e1k_wr(E1K_RDBAH, 0);
    e1k_wr(E1K_RDBAL, rx_phys);
    e1k_wr(E1K_RDLEN, RX_DESC_COUNT * sizeof(e1k_rx_desc_t));
    e1k_wr(E1K_RDH,   0);
    e1k_wr(E1K_RDT,   RX_DESC_COUNT-1);
    e1k_wr(E1K_RCTL,  RCTL_EN|RCTL_BAM|RCTL_BSIZE_2048|RCTL_SECRC|RCTL_MPE);
    rx_tail = 0;

    /* Инициализируем TX дескрипторы */
    for (int i=0;i<TX_DESC_COUNT;i++){
        e1k_memset(&tx_desc[i],0,sizeof(tx_desc[i]));
        tx_desc[i].addr   = (u64)(uintptr_t)tx_buf[i];
        tx_desc[i].status = 0x01; /* DD = free */
    }
    u32 tx_phys = (u32)(uintptr_t)tx_desc;
    e1k_wr(E1K_TDBAH, 0);
    e1k_wr(E1K_TDBAL, tx_phys);
    e1k_wr(E1K_TDLEN, TX_DESC_COUNT * sizeof(e1k_tx_desc_t));
    e1k_wr(E1K_TDH,   0);
    e1k_wr(E1K_TDT,   0);
    e1k_wr(E1K_TCTL,  TCTL_EN|TCTL_PSP|(0x10<<TCTL_CT_SHIFT)|(0x40<<TCTL_COLD_SHIFT));
    e1k_wr(E1K_TIPG,  10 | (8<<10) | (6<<20));
    tx_head = tx_tail = 0;

    /* Очищаем Multicast Table */
    for (int i=0;i<128;i++) e1k_wr(E1K_MTA+i*4, 0);

    /* Записываем MAC в RAL/RAH */
    e1k_wr(E1K_RAL0, (u32)e1k_mac[0]|((u32)e1k_mac[1]<<8)|
                     ((u32)e1k_mac[2]<<16)|((u32)e1k_mac[3]<<24));
    e1k_wr(E1K_RAH0, (u32)e1k_mac[4]|((u32)e1k_mac[5]<<8)|(1u<<31));

    e1k_ready = true;
    return true;
}

/* ---- Отправка пакета ---- */
bool e1000_send(const void *data, u16 len) {
    if (!e1k_ready || len==0 || len>2000) return false;

    u32 slot = tx_tail % TX_DESC_COUNT;
    /* Ждём освобождения слота */
    int tries = 100000;
    while (!(tx_desc[slot].status & 0x01) && tries--);
    if (tries<=0) return false;

    e1k_memcpy(tx_buf[slot], data, len);
    tx_desc[slot].length  = len;
    tx_desc[slot].cmd     = TX_CMD_EOP|TX_CMD_IFCS|TX_CMD_RS;
    tx_desc[slot].status  = 0;
    tx_desc[slot].cso     = 0;
    tx_desc[slot].css     = 0;
    tx_desc[slot].special = 0;
    tx_tail = (tx_tail+1) % TX_DESC_COUNT;
    e1k_wr(E1K_TDT, tx_tail);
    return true;
}

/* ---- Polling RX ---- */
void e1000_poll(void) {
    if (!e1k_ready) return;
    while (rx_desc[rx_tail].status & RX_STATUS_DD) {
        u16 len = rx_desc[rx_tail].length;
        if (len>0 && len<=2048 && e1k_rx_cb)
            e1k_rx_cb(rx_buf[rx_tail], len);
        rx_desc[rx_tail].status = 0;
        u32 old_tail = rx_tail;
        rx_tail = (rx_tail+1) % RX_DESC_COUNT;
        e1k_wr(E1K_RDT, old_tail);
    }
    /* Очищаем прерывания */
    e1k_rd(E1K_ICR);
}

/* ---- API ---- */
bool e1000_ready(void)                   { return e1k_ready; }
bool e1000_link_up(void) {
    if (!e1k_ready) return false;
    return (e1k_rd(E1K_STATUS) & 0x02) != 0;
}
void e1000_get_mac(u8 *out)             { e1k_memcpy(out, e1k_mac, 6); }
void e1000_set_rx_callback(void(*cb)(const u8*,u16)){ e1k_rx_cb=cb; }
bool e1000_init_net(void) { return e1000_init(); }
