/*
 * genesisOS v5.0 — VirtIO-Net Driver
 * Поддержка виртуальных сетей в QEMU/KVM, VirtualBox, VMware
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"



static void vio_memset(void*s,int c,size_t n){u8*p=s;while(n--)*p++=(u8)c;}
static void vio_memcpy(void*d,const void*s,size_t n){u8*dp=d;const u8*sp=s;while(n--)*dp++=*sp++;}

/* ---- PCI ---- */
#define PCI_ADDR 0xCF8
#define PCI_DATA 0xCFC
static u32 pci_rd(u8 bus,u8 sl,u8 fn,u8 off){
    outl(PCI_ADDR,(1u<<31)|((u32)bus<<16)|((u32)sl<<11)|((u32)fn<<8)|(off&0xFC));
    return inl(PCI_DATA);}
static void pci_wr(u8 bus,u8 sl,u8 fn,u8 off,u32 v){
    outl(PCI_ADDR,(1u<<31)|((u32)bus<<16)|((u32)sl<<11)|((u32)fn<<8)|(off&0xFC));
    outl(PCI_DATA,v);}

/* VirtIO PCI IDs */
#define VIRTIO_VENDOR  0x1AF4
#define VIRTIO_NET_DID 0x1000  /* legacy */
#define VIRTIO_NET_DID2 0x1041 /* modern */

/* VirtIO регистры (legacy I/O) */
#define VIRTIO_PCI_HOST_FEATURES   0x00
#define VIRTIO_PCI_GUEST_FEATURES  0x04
#define VIRTIO_PCI_QUEUE_PFN       0x08
#define VIRTIO_PCI_QUEUE_SIZE      0x0C
#define VIRTIO_PCI_QUEUE_SEL       0x0E
#define VIRTIO_PCI_QUEUE_NOTIFY    0x10
#define VIRTIO_PCI_STATUS          0x12
#define VIRTIO_PCI_ISR             0x13
#define VIRTIO_PCI_CONFIG          0x14

#define VIRTIO_STATUS_ACK          1
#define VIRTIO_STATUS_DRIVER       2
#define VIRTIO_STATUS_DRIVER_OK    4
#define VIRTIO_STATUS_FEATURES_OK  8
#define VIRTIO_STATUS_FAILED       0x80

#define VIRTIO_NET_F_MAC      (1u<<5)
#define VIRTIO_NET_F_STATUS   (1u<<16)

/* VirtQueue дескрипторы */
#define VIRTQ_DESC_F_NEXT     1
#define VIRTQ_DESC_F_WRITE    2

typedef struct __attribute__((packed)) {
    u64 addr;
    u32 len;
    u16 flags;
    u16 next;
} virtq_desc_t;

typedef struct __attribute__((packed)) {
    u16 flags;
    u16 idx;
    u16 ring[];
} virtq_avail_t;

typedef struct __attribute__((packed)) {
    u32 id;
    u32 len;
} virtq_used_elem_t;

typedef struct __attribute__((packed)) {
    u16 flags;
    u16 idx;
    virtq_used_elem_t ring[];
} virtq_used_t;

#define VQ_SIZE   64
#define PAGE_SIZE 4096

/* VirtIO Net заголовок */
typedef struct __attribute__((packed)) {
    u8  flags;
    u8  gso_type;
    u16 hdr_len;
    u16 gso_size;
    u16 csum_start;
    u16 csum_offset;
} virtio_net_hdr_t;

/* Queue буферы — выровнены на страницу */
static u8 rxq_mem[PAGE_SIZE*4] __attribute__((aligned(PAGE_SIZE)));
static u8 txq_mem[PAGE_SIZE*4] __attribute__((aligned(PAGE_SIZE)));
static u8 rx_pkt_buf[VQ_SIZE][2048];
static virtio_net_hdr_t rx_hdr[VQ_SIZE];
static virtio_net_hdr_t tx_hdr;
static u8 tx_pkt_buf[2048];

static u16  vio_iobase  = 0;
static bool vio_ready   = false;
static u8   vio_mac[6];
static u16  rx_last_used = 0;
static u16  tx_last_avail = 0;

static void (*vio_rx_cb)(const u8*,u16) = NULL;

/* Макросы для доступа к vring */
#define RX_DESC(i)  ((virtq_desc_t*)(rxq_mem))
#define RX_AVAIL    ((virtq_avail_t*)(rxq_mem + VQ_SIZE*sizeof(virtq_desc_t)))
#define RX_USED     ((virtq_used_t*)(rxq_mem + ((VQ_SIZE*sizeof(virtq_desc_t) + \
                    sizeof(virtq_avail_t)+VQ_SIZE*2+2+4095)&~4095u)))

#define TX_DESC(i)  ((virtq_desc_t*)(txq_mem))
#define TX_AVAIL    ((virtq_avail_t*)(txq_mem + VQ_SIZE*sizeof(virtq_desc_t)))
#define TX_USED     ((virtq_used_t*)(txq_mem + ((VQ_SIZE*sizeof(virtq_desc_t) + \
                    sizeof(virtq_avail_t)+VQ_SIZE*2+2+4095)&~4095u)))

static bool vio_pci_find(void) {
    for (u8 bus=0;bus<32;bus++)
        for (u8 sl=0;sl<32;sl++){
            u32 id=pci_rd(bus,sl,0,0);
            if ((id&0xFFFF)!=VIRTIO_VENDOR) continue;
            u16 did=(u16)(id>>16);
            if (did==VIRTIO_NET_DID || did==VIRTIO_NET_DID2){
                /* Subsystem ID 1 = network */
                u32 ss=pci_rd(bus,sl,0,0x2C);
                if ((ss&0xFFFF)!=1 && did==VIRTIO_NET_DID) continue;
                pci_wr(bus,sl,0,0x04, pci_rd(bus,sl,0,0x04)|0x05);
                u32 bar0=pci_rd(bus,sl,0,0x10);
                if (bar0&1){ vio_iobase=(u16)(bar0&0xFFFC); return true; }
            }
        }
    return false;
}

static void vio_queue_setup(u16 qidx, void *mem) {
    outw(vio_iobase+VIRTIO_PCI_QUEUE_SEL, qidx);
    outl(vio_iobase+VIRTIO_PCI_QUEUE_PFN,
         (u32)(uintptr_t)mem / PAGE_SIZE);
}

bool virtio_net_init(void) {
    vio_ready = false;
    if (!vio_pci_find()) return false;

    /* Инициализация по спецификации VirtIO legacy */
    outb(vio_iobase+VIRTIO_PCI_STATUS, 0);           /* Reset */
    outb(vio_iobase+VIRTIO_PCI_STATUS, VIRTIO_STATUS_ACK);
    outb(vio_iobase+VIRTIO_PCI_STATUS,
         VIRTIO_STATUS_ACK|VIRTIO_STATUS_DRIVER);

    /* Фичи: только MAC */
    u32 host_features = inl(vio_iobase+VIRTIO_PCI_HOST_FEATURES);
    u32 guest_features = host_features & (VIRTIO_NET_F_MAC);
    outl(vio_iobase+VIRTIO_PCI_GUEST_FEATURES, guest_features);

    /* Читаем MAC из конфиг-пространства */
    if (host_features & VIRTIO_NET_F_MAC) {
        for (int i=0;i<6;i++)
            vio_mac[i] = inb(vio_iobase+VIRTIO_PCI_CONFIG+i);
    } else {
        /* Синтетический MAC */
        vio_mac[0]=0x52; vio_mac[1]=0x54; vio_mac[2]=0x00;
        vio_mac[3]=0x12; vio_mac[4]=0x34; vio_mac[5]=0x56;
    }

    /* Настраиваем очереди */
    vio_memset(rxq_mem, 0, sizeof(rxq_mem));
    vio_memset(txq_mem, 0, sizeof(txq_mem));

    /* RX queue = 0: заполняем авайл + описы */
    virtq_desc_t  *rxd  = RX_DESC(0);
    virtq_avail_t *rxa  = RX_AVAIL;
    for (int i=0; i<VQ_SIZE; i+=2) {
        /* Два дескрипотра: заголовок + данные */
        rxd[i].addr  = (u64)(uintptr_t)&rx_hdr[i/2];
        rxd[i].len   = sizeof(virtio_net_hdr_t);
        rxd[i].flags = VIRTQ_DESC_F_WRITE|VIRTQ_DESC_F_NEXT;
        rxd[i].next  = i+1;
        rxd[i+1].addr  = (u64)(uintptr_t)rx_pkt_buf[i/2];
        rxd[i+1].len   = 2048;
        rxd[i+1].flags = VIRTQ_DESC_F_WRITE;
        rxd[i+1].next  = 0;
        rxa->ring[i/2] = i;
    }
    rxa->idx = VQ_SIZE/2;
    vio_queue_setup(0, rxq_mem);

    /* TX queue = 1 */
    vio_queue_setup(1, txq_mem);

    rx_last_used  = 0;
    tx_last_avail = 0;

    outb(vio_iobase+VIRTIO_PCI_STATUS,
         VIRTIO_STATUS_ACK|VIRTIO_STATUS_DRIVER|VIRTIO_STATUS_DRIVER_OK);

    vio_ready = true;
    return true;
}

bool virtio_net_send(const void *data, u16 len) {
    if (!vio_ready || len==0 || len>1514) return false;

    virtq_desc_t  *txd = TX_DESC(0);
    virtq_avail_t *txa = TX_AVAIL;

    u32 slot = (tx_last_avail*2) % VQ_SIZE;
    vio_memset(&tx_hdr, 0, sizeof(tx_hdr));
    vio_memcpy(tx_pkt_buf, data, len);

    txd[slot].addr  = (u64)(uintptr_t)&tx_hdr;
    txd[slot].len   = sizeof(virtio_net_hdr_t);
    txd[slot].flags = VIRTQ_DESC_F_NEXT;
    txd[slot].next  = slot+1;
    txd[slot+1].addr  = (u64)(uintptr_t)tx_pkt_buf;
    txd[slot+1].len   = len;
    txd[slot+1].flags = 0;
    txd[slot+1].next  = 0;

    txa->ring[txa->idx % VQ_SIZE] = slot;
    txa->idx++;
    tx_last_avail++;

    /* Notify TX queue=1 */
    outw(vio_iobase+VIRTIO_PCI_QUEUE_NOTIFY, 1);
    return true;
}

void virtio_net_poll(void) {
    if (!vio_ready) return;
    /* Очищаем ISR */
    inb(vio_iobase+VIRTIO_PCI_ISR);

    virtq_used_t *rxu = RX_USED;
    virtq_avail_t *rxa = RX_AVAIL;
    virtq_desc_t  *rxd = RX_DESC(0);

    while (rx_last_used != rxu->idx) {
        virtq_used_elem_t *e = &rxu->ring[rx_last_used % VQ_SIZE];
        u32 desc_id = e->id;
        u32 total_len = e->len;
        rx_last_used++;

        if (total_len > sizeof(virtio_net_hdr_t)) {
            u32 data_len = total_len - sizeof(virtio_net_hdr_t);
            /* buf = второй дескрипор */
            u32 data_slot = desc_id+1;
            if (data_slot < VQ_SIZE && vio_rx_cb) {
                u8 *buf = (u8*)(uintptr_t)rxd[data_slot].addr;
                vio_rx_cb(buf, (u16)data_len);
            }
        }
        /* Возвращаем дескрипторы */
        rxa->ring[rxa->idx % VQ_SIZE] = desc_id;
        rxa->idx++;
    }
    /* Notify RX queue=0 */
    outw(vio_iobase+VIRTIO_PCI_QUEUE_NOTIFY, 0);
}

bool virtio_net_ready(void)                  { return vio_ready; }
bool virtio_net_link_up(void)                { return vio_ready; }
void virtio_net_get_mac(u8 *out)             { vio_memcpy(out,vio_mac,6); }
void virtio_net_set_rx_cb(void(*cb)(const u8*,u16)){ vio_rx_cb=cb; }
