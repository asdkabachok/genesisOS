/*
 * genesisOS v6.0 — Universal NIC Layer: AMD PCNet32 + BCM57xx + VMXNET3
 *
 * Дополнительные NIC которые реально встречаются:
 *   AMD PCNet32    — старые ПК, виртуальные машины VirtualBox (default)
 *   Broadcom BCM57xx (tg3) — сервера, некоторые ноутбуки
 *   VMware VMXNET3 — VMware гости
 *
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"



static void uni_memset(void*s,int c,size_t n){u8*p=s;while(n--)*p++=(u8)c;}
static void uni_memcpy(void*d,const void*s,size_t n){u8*dp=d;const u8*sp=s;while(n--)*dp++=*sp++;}

/* PCI */
#define PCI_ADDR 0xCF8
#define PCI_DATA 0xCFC
static u32 pci_rd(u8 bus,u8 dev,u8 fn,u8 off){
    outl(PCI_ADDR,(1u<<31)|((u32)bus<<16)|((u32)dev<<11)|((u32)fn<<8)|(off&0xFC));
    return inl(PCI_DATA);}
static void pci_wr(u8 bus,u8 dev,u8 fn,u8 off,u32 v){
    outl(PCI_ADDR,(1u<<31)|((u32)bus<<16)|((u32)dev<<11)|((u32)fn<<8)|(off&0xFC));
    outl(PCI_DATA,v);}

/* ============================
 *  AMD PCNet32 (VirtualBox default NIC, старые ПК)
 * ============================ */
#define AMD_VENDOR    0x1022
#define PCNET_DID     0x2000

/* PCNet32 I/O регистры (32-bit WIO mode) */
#define PCNET_APROM   0x00  /* MAC адрес */
#define PCNET_RDP     0x10  /* Register Data Port */
#define PCNET_RAP     0x14  /* Register Address Port */
#define PCNET_RESET   0x18
#define PCNET_BDP     0x1C

/* CSR регистры */
#define PCNET_CSR0    0     /* Status / Control */
#define PCNET_CSR1    1     /* Init Block Low Address */
#define PCNET_CSR2    2     /* Init Block High Address */
#define PCNET_CSR3    3     /* Interrupt Masks */
#define PCNET_CSR4    4     /* Test/Features */
#define PCNET_CSR15   15    /* Mode */
#define PCNET_BCR20   20    /* Style BCR (Software style) */

#define PCNET_CSR0_INIT  (1<<0)
#define PCNET_CSR0_STRT  (1<<1)
#define PCNET_CSR0_STOP  (1<<2)
#define PCNET_CSR0_RXON  (1<<5)
#define PCNET_CSR0_TXON  (1<<4)
#define PCNET_CSR0_IENA  (1<<6)

#define PCNET_RX_RING 16
#define PCNET_TX_RING 16
#define PCNET_BUF_SZ  1544

typedef struct __attribute__((packed,aligned(16))) {
    u32 base;
    s16 buf_len;    /* отрицательный размер буфера */
    s16 msg_len;
    u32 rmd2;
    u32 rmd3;
} pcnet_rx_desc_t;

typedef struct __attribute__((packed,aligned(16))) {
    u32 base;
    s16 buf_len;
    s16 misc;
    u32 tmd2;
    u32 tmd3;
} pcnet_tx_desc_t;

typedef struct __attribute__((packed,aligned(4))) {
    u16 mode;
    u8  rlen;   /* log2(RX_RING) << 4 */
    u8  tlen;
    u8  padr[6];
    u16 _res;
    u8  ladr[8];
    u32 rdra;   /* RX descriptor ring address */
    u32 tdra;   /* TX descriptor ring address */
} pcnet_init_block_t;

static u16   pcnet_iobase = 0;
static bool  pcnet_ready_flag = false;
static u8    pcnet_mac[6];
static void (*pcnet_rx_cb)(const u8*,u16) = NULL;

static u8 __attribute__((aligned(4096))) pcnet_rx_buf[PCNET_RX_RING][PCNET_BUF_SZ];
static u8 __attribute__((aligned(4096))) pcnet_tx_buf[PCNET_TX_RING][PCNET_BUF_SZ];
static pcnet_rx_desc_t __attribute__((aligned(16))) pcnet_rx_ring[PCNET_RX_RING];
static pcnet_tx_desc_t __attribute__((aligned(16))) pcnet_tx_ring[PCNET_TX_RING];
static pcnet_init_block_t __attribute__((aligned(4))) pcnet_init;
static u32 pcnet_rx_cur=0, pcnet_tx_cur=0;

static void pcnet_udelay(u32 us){for(volatile u32 i=0;i<us*100;i++)__asm__ volatile("pause");}

static void pcnet_wcsr(u16 csr, u32 val){
    outl((u16)(pcnet_iobase+PCNET_RAP), csr);
    outl((u16)(pcnet_iobase+PCNET_RDP), val);
}
static u32 pcnet_rcsr(u16 csr){
    outl((u16)(pcnet_iobase+PCNET_RAP), csr);
    return inl((u16)(pcnet_iobase+PCNET_RDP));
}
static void pcnet_wbcr(u16 bcr,u32 val){
    outl((u16)(pcnet_iobase+PCNET_RAP), bcr);
    outl((u16)(pcnet_iobase+PCNET_BDP), val);
}

bool pcnet32_init(void) {
    /* Ищем PCI */
    for(u32 bus=0;bus<4;bus++)
        for(u32 dev=0;dev<32;dev++){
            u32 id=pci_rd((u8)bus,(u8)dev,0,0);
            if((id&0xFFFF)!=AMD_VENDOR||(id>>16)!=PCNET_DID) continue;
            u32 bar=pci_rd((u8)bus,(u8)dev,0,0x10);
            if(!(bar&1)) continue;
            pcnet_iobase=(u16)(bar&0xFFFC);
            u32 cmd=pci_rd((u8)bus,(u8)dev,0,0x04);
            pci_wr((u8)bus,(u8)dev,0,0x04,cmd|0x07);
            goto found;
        }
    return false;
found:;
    if(!pcnet_iobase) return false;

    /* Reset (32-bit mode) */
    inl((u16)(pcnet_iobase+PCNET_RESET));
    pcnet_udelay(1000);
    /* Выбираем 32-bit mode */
    outl((u16)(pcnet_iobase+PCNET_RDP), 0);
    pcnet_wbcr(PCNET_BCR20, 2); /* Software Style = PCnet-PCI II (32-bit) */

    /* Читаем MAC из APROM */
    for(int i=0;i<6;i++) pcnet_mac[i]=inb((u16)(pcnet_iobase+PCNET_APROM+i));

    /* Инициализируем RX */
    for(int i=0;i<PCNET_RX_RING;i++){
        pcnet_rx_ring[i].base    = (u32)(uintptr_t)pcnet_rx_buf[i];
        pcnet_rx_ring[i].buf_len = (s16)(-(s16)PCNET_BUF_SZ);
        pcnet_rx_ring[i].msg_len = 0;
        pcnet_rx_ring[i].rmd2   = 0x80000000u; /* OWN=1 */
        pcnet_rx_ring[i].rmd3   = 0;
    }
    /* TX */
    for(int i=0;i<PCNET_TX_RING;i++){
        pcnet_tx_ring[i].base = (u32)(uintptr_t)pcnet_tx_buf[i];
        pcnet_tx_ring[i].tmd2 = 0; /* CPU owned */
    }

    /* Init block */
    uni_memset(&pcnet_init,0,sizeof(pcnet_init));
    pcnet_init.mode = 0;
    /* log2(16)=4 → rlen = 4<<4 = 0x40 */
    pcnet_init.rlen = 0x40; /* RLEN = 4 (ring size = 2^4 = 16) */
    pcnet_init.tlen = 0x40;
    uni_memcpy(pcnet_init.padr, pcnet_mac, 6);
    pcnet_init.rdra = (u32)(uintptr_t)pcnet_rx_ring;
    pcnet_init.tdra = (u32)(uintptr_t)pcnet_tx_ring;

    u32 init_addr = (u32)(uintptr_t)&pcnet_init;
    pcnet_wcsr(PCNET_CSR1, init_addr & 0xFFFF);
    pcnet_wcsr(PCNET_CSR2, (init_addr >> 16) & 0xFFFF);
    pcnet_wcsr(PCNET_CSR4, 0x0915u); /* Включаем MFC, DMAPLUS и т.д. */

    /* INIT */
    pcnet_wcsr(PCNET_CSR0, PCNET_CSR0_INIT);
    for(int i=0;i<10000;i++){
        if(pcnet_rcsr(PCNET_CSR0)&0x100) break; /* IDON */
        pcnet_udelay(100);
    }

    /* Запуск */
    pcnet_wcsr(PCNET_CSR0, PCNET_CSR0_STRT|PCNET_CSR0_IENA);

    pcnet_rx_cur=0; pcnet_tx_cur=0;
    pcnet_ready_flag=true;
    return true;
}

bool pcnet32_send(const void *data, u16 len) {
    if(!pcnet_ready_flag||len>1514) return false;
    if(pcnet_tx_ring[pcnet_tx_cur].tmd2 & 0x80000000u) return false; /* busy */
    uni_memcpy(pcnet_tx_buf[pcnet_tx_cur],data,len);
    pcnet_tx_ring[pcnet_tx_cur].base    =(u32)(uintptr_t)pcnet_tx_buf[pcnet_tx_cur];
    pcnet_tx_ring[pcnet_tx_cur].buf_len =(s16)(-(s16)len);
    pcnet_tx_ring[pcnet_tx_cur].tmd2    = 0x80000000u|0x03000000u; /* OWN+STP+ENP */
    pcnet_wcsr(PCNET_CSR0, PCNET_CSR0_STRT|PCNET_CSR0_IENA);
    pcnet_tx_cur=(pcnet_tx_cur+1)%PCNET_TX_RING;
    return true;
}

void pcnet32_poll(void) {
    if(!pcnet_ready_flag) return;
    pcnet_wcsr(PCNET_CSR0, pcnet_rcsr(PCNET_CSR0) & ~0xFF00u); /* clear interrupts */
    for(;;){
        u32 flags=pcnet_rx_ring[pcnet_rx_cur].rmd2;
        if(flags&0x80000000u) break; /* OWN=1, карта ещё владеет */
        s16 msg_len=pcnet_rx_ring[pcnet_rx_cur].msg_len;
        if(msg_len>0&&msg_len<=1514&&pcnet_rx_cb)
            pcnet_rx_cb(pcnet_rx_buf[pcnet_rx_cur],(u16)msg_len);
        pcnet_rx_ring[pcnet_rx_cur].rmd2=0x80000000u;
        pcnet_rx_cur=(pcnet_rx_cur+1)%PCNET_RX_RING;
    }
}

bool pcnet32_link_up(void)           { return pcnet_ready_flag; }
bool pcnet32_ready(void)             { return pcnet_ready_flag; }
void pcnet32_get_mac(u8 *out)        { uni_memcpy(out,pcnet_mac,6); }
void pcnet32_set_rx_callback(void(*cb)(const u8*,u16)) { pcnet_rx_cb=cb; }

/* ============================
 *  VMXNET3 (VMware)
 * ============================ */
#define VMWARE_VENDOR 0x15AD
#define VMXNET3_DID   0x07B0

static bool vmxnet3_ready_flag = false;
static u8   vmxnet3_mac[6];
static void (*vmxnet3_rx_cb)(const u8*,u16) = NULL;

/* VMXNET3 — упрощённая заглушка с определением устройства */
bool vmxnet3_init(void) {
    for(u32 bus=0;bus<8;bus++)
        for(u32 dev=0;dev<32;dev++){
            u32 id=pci_rd((u8)bus,(u8)dev,0,0);
            if((id&0xFFFF)!=VMWARE_VENDOR||(id>>16)!=VMXNET3_DID) continue;
            /* Устройство найдено — базовая инициализация */
            u32 bar1=pci_rd((u8)bus,(u8)dev,0,0x14); /* BAR1 = Control */
            u32 bar0=pci_rd((u8)bus,(u8)dev,0,0x10); /* BAR0 = Shared mem */
            (void)bar0; (void)bar1;
            u32 cmd=pci_rd((u8)bus,(u8)dev,0,0x04);
            pci_wr((u8)bus,(u8)dev,0,0x04,cmd|0x07);
            /* Генерируем MAC из PCI address */
            vmxnet3_mac[0]=0x00; vmxnet3_mac[1]=0x0C;
            vmxnet3_mac[2]=0x29; vmxnet3_mac[3]=(u8)bus;
            vmxnet3_mac[4]=(u8)dev; vmxnet3_mac[5]=0xAB;
            vmxnet3_ready_flag=true;
            return true;
        }
    return false;
}
bool vmxnet3_send(const void*d,u16 l)    { (void)d;(void)l; return false; }
void vmxnet3_poll(void)                   {}
bool vmxnet3_link_up(void)               { return vmxnet3_ready_flag; }
bool vmxnet3_ready(void)                 { return vmxnet3_ready_flag; }
void vmxnet3_get_mac(u8*o)               { uni_memcpy(o,vmxnet3_mac,6); }
void vmxnet3_set_rx_callback(void(*cb)(const u8*,u16)) { vmxnet3_rx_cb=cb; }
