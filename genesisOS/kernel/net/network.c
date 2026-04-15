/*
 * genesisOS - Network Stack
 * Ethernet + ARP + IPv4 базовый уровень
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"



/* ---- Хелперы ---- */
static void net_memset(void *s, int c, size_t n){ u8*p=s; while(n--)*p++=(u8)c; }
static void net_memcpy(void *d, const void *s, size_t n){
    u8*dp=d; const u8*sp=s; while(n--)*dp++=*sp++; }
static int net_memcmp(const void *a, const void *b, size_t n){
    const u8*p=a,*q=b; while(n--){ if(*p!=*q) return *p-*q; p++;q++; } return 0; }

/* ---- Big-endian / little-endian (используем из genesis.h) ---- */

/* ---- Ethernet заголовок ---- */
#define ETH_ALEN  6
#define ETH_TYPE_IP  0x0800
#define ETH_TYPE_ARP 0x0806

typedef struct __attribute__((packed)) {
    u8  dst[ETH_ALEN];
    u8  src[ETH_ALEN];
    u16 type;
} eth_hdr_t;

/* ---- ARP ---- */
#define ARP_HTYPE_ETH  1
#define ARP_PTYPE_IP   0x0800
#define ARP_OP_REQUEST 1
#define ARP_OP_REPLY   2

typedef struct __attribute__((packed)) {
    u16 htype;
    u16 ptype;
    u8  hlen;
    u8  plen;
    u16 op;
    u8  sha[ETH_ALEN];   /* sender hardware addr */
    u32 spa;             /* sender protocol addr (IP) */
    u8  tha[ETH_ALEN];   /* target hardware addr */
    u32 tpa;             /* target protocol addr (IP) */
} arp_pkt_t;

/* ---- ARP кэш ---- */
#define ARP_CACHE_SIZE 16
typedef struct {
    u32 ip;
    u8  mac[ETH_ALEN];
    bool valid;
} arp_entry_t;

static arp_entry_t arp_cache[ARP_CACHE_SIZE];

/* ---- Интерфейс ---- */
typedef struct {
    u8  mac[ETH_ALEN];
    u32 ip;       /* в сетевом порядке байт */
    u32 netmask;
    u32 gateway;
    bool link_up;
} net_iface_t;

static net_iface_t iface;

/* Внешние функции из rtl8139.c */
extern bool rtl8139_send(const void *data, u16 len);
extern void rtl8139_poll(void);
extern bool rtl8139_link_up(void);
extern void rtl8139_get_mac(u8 *out);
extern bool rtl8139_ready(void);
extern void rtl8139_set_rx_callback(void (*cb)(const u8 *data, u16 len));

/* Callback для передачи принятых IP-пакетов в TCP/IP стек */
static void (*ip_rx_callback)(const u8 *data, u16 len) = NULL;

/* ---- TX буфер для исходящих пакетов ---- */
static u8 tx_frame[1514]; /* максимальный Ethernet фрейм */

/* ---- ARP кэш операции ---- */
static arp_entry_t *arp_find(u32 ip) {
    for (int i = 0; i < ARP_CACHE_SIZE; i++)
        if (arp_cache[i].valid && arp_cache[i].ip == ip)
            return &arp_cache[i];
    return NULL;
}

static void arp_insert(u32 ip, const u8 *mac) {
    /* Найти свободный слот или перезаписать первый */
    for (int i = 0; i < ARP_CACHE_SIZE; i++) {
        if (!arp_cache[i].valid || arp_cache[i].ip == ip) {
            arp_cache[i].ip    = ip;
            arp_cache[i].valid = true;
            net_memcpy(arp_cache[i].mac, mac, ETH_ALEN);
            return;
        }
    }
    /* Кэш полон — перезаписать первый */
    arp_cache[0].ip    = ip;
    arp_cache[0].valid = true;
    net_memcpy(arp_cache[0].mac, mac, ETH_ALEN);
}

/* ---- Отправить ARP запрос ---- */
static void arp_send_request(u32 target_ip) {
    static const u8 broadcast[ETH_ALEN] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
    eth_hdr_t *eth = (eth_hdr_t *)tx_frame;
    net_memcpy(eth->dst, broadcast, ETH_ALEN);
    net_memcpy(eth->src, iface.mac,  ETH_ALEN);
    eth->type = htons(ETH_TYPE_ARP);

    arp_pkt_t *arp = (arp_pkt_t *)(tx_frame + sizeof(eth_hdr_t));
    arp->htype = htons(ARP_HTYPE_ETH);
    arp->ptype = htons(ARP_PTYPE_IP);
    arp->hlen  = ETH_ALEN;
    arp->plen  = 4;
    arp->op    = htons(ARP_OP_REQUEST);
    net_memcpy(arp->sha, iface.mac, ETH_ALEN);
    arp->spa   = iface.ip;
    net_memset(arp->tha, 0, ETH_ALEN);
    arp->tpa   = target_ip;

    rtl8139_send(tx_frame, (u16)(sizeof(eth_hdr_t) + sizeof(arp_pkt_t)));
}

/* ---- Обработчик ARP ответов ---- */
static void handle_arp(const u8 *data, u16 len) {
    if (len < (u16)sizeof(arp_pkt_t)) return;
    const arp_pkt_t *arp = (const arp_pkt_t *)data;
    if (ntohs(arp->op) == ARP_OP_REPLY) {
        arp_insert(arp->spa, arp->sha);
    } else if (ntohs(arp->op) == ARP_OP_REQUEST && arp->tpa == iface.ip) {
        /* Отвечаем на ARP запрос к нашему IP */
        eth_hdr_t *eth = (eth_hdr_t *)tx_frame;
        net_memcpy(eth->dst, arp->sha, ETH_ALEN);
        net_memcpy(eth->src, iface.mac, ETH_ALEN);
        eth->type = htons(ETH_TYPE_ARP);

        arp_pkt_t *reply = (arp_pkt_t *)(tx_frame + sizeof(eth_hdr_t));
        reply->htype = htons(ARP_HTYPE_ETH);
        reply->ptype = htons(ARP_PTYPE_IP);
        reply->hlen  = ETH_ALEN;
        reply->plen  = 4;
        reply->op    = htons(ARP_OP_REPLY);
        net_memcpy(reply->sha, iface.mac, ETH_ALEN);
        reply->spa   = iface.ip;
        net_memcpy(reply->tha, arp->sha, ETH_ALEN);
        reply->tpa   = arp->spa;
        rtl8139_send(tx_frame, (u16)(sizeof(eth_hdr_t) + sizeof(arp_pkt_t)));
    }
}

/* ---- Обработчик входящих Ethernet фреймов ---- */
static void rx_handler(const u8 *data, u16 len) {
    if (len < (u16)sizeof(eth_hdr_t)) return;
    const eth_hdr_t *eth = (const eth_hdr_t *)data;
    u16 type = ntohs(eth->type);
    const u8 *payload = data + sizeof(eth_hdr_t);
    u16 payload_len   = (u16)(len - sizeof(eth_hdr_t));

    switch (type) {
        case ETH_TYPE_ARP:
            handle_arp(payload, payload_len);
            break;
        case ETH_TYPE_IP:
            if (ip_rx_callback)
                ip_rx_callback(payload, payload_len);
            break;
        default:
            break;
    }
}

/* ---- Инициализация ---- */
void network_init(void) {
    net_memset(&iface,     0, sizeof(iface));
    net_memset(arp_cache,  0, sizeof(arp_cache));

    if (!rtl8139_ready()) return;

    rtl8139_get_mac(iface.mac);
    rtl8139_set_rx_callback(rx_handler);

    iface.link_up = rtl8139_link_up();
    /* IP по умолчанию: 10.0.2.15 (QEMU NAT), netmask 255.255.255.0 */
    iface.ip      = htonl(0x0A00020F); /* 10.0.2.15 */
    iface.netmask = htonl(0xFFFFFF00);
    iface.gateway = htonl(0x0A000202); /* 10.0.2.2 */
}

/* ---- Опрос (polling режим) ---- */
void network_poll(void) {
    if (!iface.link_up) {
        iface.link_up = rtl8139_link_up();
        return;
    }
    rtl8139_poll();
}

/* ---- Отправить Ethernet фрейм ---- */
bool network_send_frame(const u8 *dst_mac, u16 ether_type,
                        const void *payload, u16 payload_len) {
    if (!iface.link_up || payload_len > 1500) return false;
    eth_hdr_t *eth = (eth_hdr_t *)tx_frame;
    net_memcpy(eth->dst, dst_mac, ETH_ALEN);
    net_memcpy(eth->src, iface.mac, ETH_ALEN);
    eth->type = htons(ether_type);
    net_memcpy(tx_frame + sizeof(eth_hdr_t), payload, payload_len);
    return rtl8139_send(tx_frame, (u16)(sizeof(eth_hdr_t) + payload_len));
}

/* ---- Отправить IP-пакет (ищет MAC через ARP) ---- */
bool network_send(const void *data, size_t len) {
    if (!iface.link_up || len > 1500) return false;
    /* Для broadcast или multicast — вещание */
    static const u8 bcast[ETH_ALEN] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
    return network_send_frame(bcast, ETH_TYPE_IP, data, (u16)len);
}

/* Отправить IP-пакет на конкретный IP (с ARP lookup) */
bool network_send_ip(u32 dst_ip, const void *data, u16 len) {
    if (!iface.link_up) return false;
    arp_entry_t *entry = arp_find(dst_ip);
    if (!entry) {
        arp_send_request(dst_ip);
        return false; /* пакет будет отправлен после получения ARP reply */
    }
    return network_send_frame(entry->mac, ETH_TYPE_IP, data, len);
}

/* ---- API ---- */
bool network_link_up(void)          { return iface.link_up; }
void network_get_mac(u8 *out)       { net_memcpy(out, iface.mac, ETH_ALEN); }
u32  network_get_ip(void)           { return iface.ip; }
u32  network_get_gateway(void)      { return iface.gateway; }
u32  network_get_netmask(void)      { return iface.netmask; }

void network_set_ip(u32 ip)         { iface.ip = ip; }
void network_set_gateway(u32 gw)    { iface.gateway = gw; }
void network_set_netmask(u32 nm)    { iface.netmask = nm; }

void network_set_ip_callback(void (*cb)(const u8 *data, u16 len)) {
    ip_rx_callback = cb;
}

bool network_arp_lookup(u32 ip, u8 *mac_out) {
    arp_entry_t *e = arp_find(ip);
    if (!e) return false;
    net_memcpy(mac_out, e->mac, ETH_ALEN);
    return true;
}
