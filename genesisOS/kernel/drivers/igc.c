/*
 * genesisOS v6.0 — Intel I219/I225/I226 GbE / 2.5GbE Driver (IGC/IGBE)
 *
 * Охватывает все современные Intel платформы (2015–2024):
 *   I219-LM/V   — Skylake, Kaby Lake, Coffee Lake, Comet Lake, Tiger Lake, Alder Lake, Raptor Lake
 *   I225-LM/V   — Tiger Lake, Alder Lake (2.5GbE)
 *   I226-LM/V   — Raptor Lake, Meteor Lake (2.5GbE)
 *
 * Device IDs:
 *   0x15B7..0x15BA, 0x15D6..0x15E3 (I219)
 *   0x15F2..0x15F3, 0x3100..0x3103 (I225)
 *   0x125B..0x125C, 0x0DC5..0x0DC8 (I226)
 *
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"


/* I/O helpers */

static void igc_memset(void*s,int c,size_t n){u8*p=s;while(n--)*p++=(u8)c;}
static void igc_memcpy(void*d,const void*s,size_t n){u8*dp=d;const u8*sp=s;while(n--)*dp++=*sp++;}

/* PCI */
#define PCI_ADDR 0xCF8
#define PCI_DATA 0xCFC
static u32 pci_rd(u8 bus,u8 dev,u8 fn,u8 off){
    outl(PCI_ADDR,(1u<<31)|((u32)bus<<16)|((u32)dev<<11)|((u32)fn<<8)|(off&0xFC));
    return inl(PCI_DATA);}
static void pci_wr(u8 bus,u8 dev,u8 fn,u8 off,u32 v){
    outl(PCI_ADDR,(1u<<31)|((u32)bus<<16)|((u32)dev<<11)|((u32)fn<<8)|(off&0xFC));
    outl(PCI_DATA,v);}

#define INTEL_VENDOR 0x8086

typedef struct { u16 did; const char *name; } igc_id_t;
static const igc_id_t igc_devids[] = {
    /* I219 */
    {0x15B7, "I219-LM (Skylake)"},
    {0x15B8, "I219-V (Skylake)"},
    {0x15B9, "I219-LM (Kaby Lake)"},
    {0x15D7, "I219-LM (Kaby Lake-H)"},
    {0x15D8, "I219-V (Kaby Lake)"},
    {0x15E3, "I219-LM (Coffee Lake)"},
    {0x15D6, "I219-V (Coffee Lake)"},
    {0x15BD, "I219-LM (Comet Lake)"},
    {0x15BE, "I219-V (Comet Lake)"},
    {0x1A1C, "I219-LM (Tiger Lake)"},
    {0x1A1D, "I219-V (Tiger Lake)"},
    {0x1A1E, "I219-LM (Alder Lake-S)"},
    {0x1A1F, "I219-V (Alder Lake-S)"},
    {0x550A, "I219-LM (Raptor Lake)"},
    {0x550B, "I219-V (Raptor Lake)"},
    /* I225 */
    {0x15F2, "I225-LM (2.5GbE, Tiger Lake)"},
    {0x15F3, "I225-V (2.5GbE, Tiger Lake)"},
    {0x3100, "I225-LM (2.5GbE, Alder Lake)"},
    {0x3101, "I225-V (2.5GbE, Alder Lake)"},
    {0x3102, "I225-IT (Industrial 2.5GbE)"},
    /* I226 */
    {0x125B, "I226-LM (2.5GbE, Raptor Lake)"},
    {0x125C, "I226-V (2.5GbE, Raptor Lake)"},
    {0x0DC5, "I226-LM (Meteor Lake)"},
    {0x0DC6, "I226-V (Meteor Lake)"},
    {0x0000, NULL}
};

/*
 * I219/I225/I226 используют тот же базовый регистровый интерфейс что и E1000e,
 * но через MMIO (BAR0 — 128KB MMIO). Регистры совместимы с E1000e.
 */

/* MMIO регистры (E1000-совместимые) */
#define IGC_CTRL      0x0000
#define IGC_STATUS    0x0008
#define IGC_CTRL_EXT  0x0018
#define IGC_MDIC      0x0020   /* MDI Control (PHY access) */
#define IGC_ICR       0x00C0   /* Interrupt Cause Read */
#define IGC_IMS       0x00D0   /* Interrupt Mask Set */
#define IGC_IMC       0x00D8   /* Interrupt Mask Clear */
#define IGC_RCTL      0x0100   /* RX Control */
#define IGC_TCTL      0x0400   /* TX Control */
#define IGC_TIPG      0x0410   /* TX Inter-Packet Gap */
#define IGC_RDBAL     0x2800   /* RX Desc Base Low */
#define IGC_RDBAH     0x2804   /* RX Desc Base High */
#define IGC_RDLEN     0x2808   /* RX Desc Ring Length */
#define IGC_RDH       0x2810   /* RX Desc Head */
#define IGC_RDT       0x2818   /* RX Desc Tail */
#define IGC_TDBAL     0x3800
#define IGC_TDBAH     0x3804
#define IGC_TDLEN     0x3808
#define IGC_TDH       0x3810
#define IGC_TDT       0x3818
#define IGC_RAL0      0x5400   /* Receive Address Low */
#define IGC_RAH0      0x5404   /* Receive Address High */

/* CTRL bits */
#define IGC_CTRL_FD   (1<<0)   /* Full Duplex */
#define IGC_CTRL_LRST (1<<3)   /* Link Reset */
#define IGC_CTRL_ASDE (1<<5)   /* Auto-Speed Detect Enable */
#define IGC_CTRL_SLU  (1<<6)   /* Set Link Up */
#define IGC_CTRL_RST  (1<<26)  /* Device Reset */

/* RCTL bits */
#define IGC_RCTL_EN   (1<<1)   /* Enable */
#define IGC_RCTL_SBP  (1<<2)   /* Store Bad Packets */
#define IGC_RCTL_UPE  (1<<3)   /* Unicast Promiscuous */
#define IGC_RCTL_MPE  (1<<4)   /* Multicast Promiscuous */
#define IGC_RCTL_BAM  (1<<15)  /* Broadcast Accept */
#define IGC_RCTL_BSIZE_2048  0           /* Buffer size = 2048 */
#define IGC_RCTL_SECRC (1<<26)  /* Strip Ethernet CRC */

/* TCTL bits */
#define IGC_TCTL_EN   (1<<1)
#define IGC_TCTL_PSP  (1<<3)
#define IGC_TCTL_CT   (0x0Fu<<4)
#define IGC_TCTL_COLD (0x3Fu<<12)

/* TX/RX дескрипторы (legacy) */
#define IGC_RX_RING 64
#define IGC_TX_RING 64
#define IGC_BUF_SZ  2048

typedef struct __attribute__((packed,aligned(16))) {
    u64 addr;
    u16 length;
    u16 checksum;
    u8  status;
    u8  errors;
    u16 special;
} igc_rx_desc_t;

typedef struct __attribute__((packed,aligned(16))) {
    u64 addr;
    u16 length;
    u8  cso;
    u8  cmd;
    u8  status;
    u8  css;
    u16 special;
} igc_tx_desc_t;

#define IGC_RXDESC_STATUS_DD  (1<<0)  /* Descriptor Done */
#define IGC_TXDESC_CMD_EOP    (1<<0)
#define IGC_TXDESC_CMD_FCS    (1<<1)
#define IGC_TXDESC_CMD_RS     (1<<3)

static u8  __attribute__((aligned(4096))) igc_rx_bufs[IGC_RX_RING][IGC_BUF_SZ];
static u8  __attribute__((aligned(4096))) igc_tx_bufs[IGC_TX_RING][IGC_BUF_SZ];
static igc_rx_desc_t __attribute__((aligned(128))) igc_rx_ring[IGC_RX_RING];
static igc_tx_desc_t __attribute__((aligned(128))) igc_tx_ring[IGC_TX_RING];

static volatile u8 *igc_mmio = NULL;
static bool igc_ready_flag = false;
static u8   igc_mac[6];
static u32  igc_rx_cur = 0;
static u32  igc_tx_cur = 0;
static void (*igc_rx_cb)(const u8*, u16) = NULL;
static char igc_name[40];

/* MMIO read/write */
static u32 igc_rd(u32 reg) {
    return *(volatile u32*)(igc_mmio + reg);
}
static void igc_wr(u32 reg, u32 val) {
    *(volatile u32*)(igc_mmio + reg) = val;
}

static void igc_udelay(u32 us) {
    for(volatile u32 i=0;i<us*100;i++) __asm__ volatile("pause");
}

static bool igc_pci_find(void) {
    for(u32 bus=0;bus<16;bus++)
        for(u32 dev=0;dev<32;dev++){
            u32 id=pci_rd((u8)bus,(u8)dev,0,0);
            if((id&0xFFFF)==0xFFFF) continue;
            if((id&0xFFFF)!=INTEL_VENDOR) continue;
            u16 did=(u16)(id>>16);
            for(int i=0;igc_devids[i].did;i++){
                if(did==igc_devids[i].did){
                    /* BAR0 = MMIO */
                    u32 bar0=pci_rd((u8)bus,(u8)dev,0,0x10);
                    if(bar0&1) continue; /* не MMIO */
                    igc_mmio=(volatile u8*)(uintptr_t)(bar0&~0xFu);
                    /* Bus Master + Memory enable */
                    u32 cmd=pci_rd((u8)bus,(u8)dev,0,0x04);
                    pci_wr((u8)bus,(u8)dev,0,0x04,cmd|0x06);
                    const char*n=igc_devids[i].name;
                    u32 nl=0; while(n[nl]&&nl<39)nl++;
                    igc_memcpy(igc_name,n,nl); igc_name[nl]=0;
                    return true;
                }
            }
        }
    return false;
}

bool igc_init(void) {
    if(!igc_pci_find()) return false;
    if(!igc_mmio)       return false;

    /* Reset */
    igc_wr(IGC_CTRL, igc_rd(IGC_CTRL)|IGC_CTRL_RST);
    igc_udelay(10000);
    while(igc_rd(IGC_CTRL) & IGC_CTRL_RST) igc_udelay(1000);

    /* Set Link Up + Auto-Speed */
    igc_wr(IGC_CTRL, IGC_CTRL_SLU|IGC_CTRL_ASDE|IGC_CTRL_FD);

    /* Читаем MAC из регистров RAL/RAH */
    u32 ral = igc_rd(IGC_RAL0);
    u32 rah = igc_rd(IGC_RAH0);
    igc_mac[0]=(u8)(ral>>0);  igc_mac[1]=(u8)(ral>>8);
    igc_mac[2]=(u8)(ral>>16); igc_mac[3]=(u8)(ral>>24);
    igc_mac[4]=(u8)(rah>>0);  igc_mac[5]=(u8)(rah>>8);

    /* Если MAC всё нули — плохо, но продолжаем */
    /* Инициализируем RX кольцо */
    igc_memset(igc_rx_ring,0,sizeof(igc_rx_ring));
    for(u32 i=0;i<IGC_RX_RING;i++)
        igc_rx_ring[i].addr=(u64)(uintptr_t)igc_rx_bufs[i];

    igc_wr(IGC_RDBAL, (u32)(uintptr_t)igc_rx_ring);
    igc_wr(IGC_RDBAH, 0);
    igc_wr(IGC_RDLEN, IGC_RX_RING*16);
    igc_wr(IGC_RDH,   0);
    igc_wr(IGC_RDT,   IGC_RX_RING-1);

    /* RCTL */
    igc_wr(IGC_RCTL, IGC_RCTL_EN|IGC_RCTL_BAM|IGC_RCTL_SECRC|IGC_RCTL_BSIZE_2048);

    /* TX кольцо */
    igc_memset(igc_tx_ring,0,sizeof(igc_tx_ring));
    for(u32 i=0;i<IGC_TX_RING;i++)
        igc_tx_ring[i].addr=(u64)(uintptr_t)igc_tx_bufs[i];

    igc_wr(IGC_TDBAL, (u32)(uintptr_t)igc_tx_ring);
    igc_wr(IGC_TDBAH, 0);
    igc_wr(IGC_TDLEN, IGC_TX_RING*16);
    igc_wr(IGC_TDH, 0);
    igc_wr(IGC_TDT, 0);

    /* TCTL */
    igc_wr(IGC_TCTL, IGC_TCTL_EN|IGC_TCTL_PSP|(15<<4)|(63<<12));
    igc_wr(IGC_TIPG, 0x0060200A); /* стандартный TIPG для GbE */

    /* Отключаем аппаратные прерывания (polling режим) */
    igc_wr(IGC_IMC, 0xFFFFFFFF);

    igc_rx_cur=0; igc_tx_cur=0;
    igc_ready_flag = true;
    return true;
}

bool igc_send(const void *data, u16 len) {
    if(!igc_ready_flag||!data||len>1514) return false;

    /* Ждём готовности дескриптора */
    u32 attempts=0;
    while(!(igc_tx_ring[igc_tx_cur].status&1)){
        /* Если статус не установлен — проверяем не занят ли HEAD==TAIL */
        if(igc_rd(IGC_TDH)==igc_tx_cur) break;
        igc_udelay(10);
        if(++attempts>10000) return false;
    }

    igc_memcpy(igc_tx_bufs[igc_tx_cur],data,len);
    igc_tx_ring[igc_tx_cur].addr   =(u64)(uintptr_t)igc_tx_bufs[igc_tx_cur];
    igc_tx_ring[igc_tx_cur].length = len;
    igc_tx_ring[igc_tx_cur].cmd    = IGC_TXDESC_CMD_EOP|IGC_TXDESC_CMD_FCS|IGC_TXDESC_CMD_RS;
    igc_tx_ring[igc_tx_cur].status = 0;

    igc_tx_cur=(igc_tx_cur+1)%IGC_TX_RING;
    igc_wr(IGC_TDT, igc_tx_cur);
    return true;
}

void igc_poll(void) {
    if(!igc_ready_flag) return;
    for(;;){
        if(!(igc_rx_ring[igc_rx_cur].status & IGC_RXDESC_STATUS_DD)) break;
        u16 len = igc_rx_ring[igc_rx_cur].length;
        if(igc_rx_cb && len>=14 && len<=1514)
            igc_rx_cb(igc_rx_bufs[igc_rx_cur], len);
        /* Возвращаем дескриптор */
        igc_rx_ring[igc_rx_cur].status=0;
        igc_rx_ring[igc_rx_cur].addr=(u64)(uintptr_t)igc_rx_bufs[igc_rx_cur];
        igc_wr(IGC_RDT, igc_rx_cur);
        igc_rx_cur=(igc_rx_cur+1)%IGC_RX_RING;
    }
}

bool igc_link_up(void) {
    if(!igc_ready_flag) return false;
    return (igc_rd(IGC_STATUS)&2)!=0; /* bit1 = LU (Link Up) */
}

bool igc_ready(void)            { return igc_ready_flag; }
void igc_get_mac(u8 *out)       { igc_memcpy(out,igc_mac,6); }
void igc_set_rx_callback(void(*cb)(const u8*,u16)) { igc_rx_cb=cb; }
const char* igc_chip_name(void) { return igc_name; }
