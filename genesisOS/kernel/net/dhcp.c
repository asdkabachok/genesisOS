/*
 * genesisOS v5.0 — DHCP Client
 * Автоматическое получение IP адреса на любом ПК/ноутбуке
 * RFC 2131 / RFC 2132
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"



static void dhcp_memset(void*s,int c,size_t n){u8*p=s;while(n--)*p++=(u8)c;}
static void dhcp_memcpy(void*d,const void*s,size_t n){u8*dp=d;const u8*sp=s;while(n--)*dp++=*sp++;}

static inline u16 htons_d(u16 x){return (u16)((x>>8)|(x<<8));}
static inline u32 htonl_d(u32 x){
    return ((x&0xFF)<<24)|((x&0xFF00)<<8)|((x>>8)&0xFF00)|((x>>24)&0xFF);}
static inline u32 ntohl_d(u32 x){return htonl_d(x);}

/* ---- DHCP пакет ---- */
#define DHCP_MAGIC     0x63825363u
#define DHCP_DISCOVER  1
#define DHCP_OFFER     2
#define DHCP_REQUEST   3
#define DHCP_ACK       5
#define DHCP_NAK       6

#define OPT_SUBNET     1
#define OPT_ROUTER     3
#define OPT_DNS        6
#define OPT_HOSTNAME   12
#define OPT_REQIP      50
#define OPT_LEASE      51
#define OPT_MSGTYPE    53
#define OPT_SERVERID   54
#define OPT_REQLIST    55
#define OPT_END        255

typedef struct __attribute__((packed)) {
    u8  op;       /* 1=request, 2=reply */
    u8  htype;    /* 1=Ethernet */
    u8  hlen;     /* 6 */
    u8  hops;
    u32 xid;      /* Transaction ID */
    u16 secs;
    u16 flags;
    u32 ciaddr;   /* Client IP */
    u32 yiaddr;   /* Your (offered) IP */
    u32 siaddr;   /* Server IP */
    u32 giaddr;   /* Gateway IP */
    u8  chaddr[16]; /* Client MAC */
    u8  sname[64];
    u8  file[128];
    u32 magic;
    u8  options[308];
} dhcp_pkt_t;

/* ---- Состояние DHCP ---- */
typedef struct {
    bool     bound;
    u32      ip;
    u32      netmask;
    u32      gateway;
    u32      dns;
    u32      server_ip;
    u32      lease_time;
    u32      xid;
    u8       mac[6];
} dhcp_state_t;

static dhcp_state_t dhcp;

/* Внешние функции сети */
extern bool net_send_udp_bcast(u16 src_port, u16 dst_port, const void *data, u16 len);
extern bool net_available(void);
extern void net_get_mac(u8 mac[6]);
extern void net_set_ip(u32 ip, u32 mask, u32 gw);
extern void net_tick(void);

static u32 ticks_dhcp = 0;

/* Простой "random" XID */
static u32 dhcp_xid(void) {
    static u32 seed = 0xDEADBEEF;
    seed ^= seed<<13; seed ^= seed>>17; seed ^= seed<<5;
    return seed;
}

static u16 dhcp_build_discover(dhcp_pkt_t *pkt) {
    dhcp_memset(pkt, 0, sizeof(dhcp_pkt_t));
    pkt->op     = 1;
    pkt->htype  = 1;
    pkt->hlen   = 6;
    pkt->xid    = htonl_d(dhcp.xid);
    pkt->flags  = htons_d(0x8000); /* Broadcast flag */
    dhcp_memcpy(pkt->chaddr, dhcp.mac, 6);
    pkt->magic  = htonl_d(DHCP_MAGIC);

    u8 *opt = pkt->options;
    *opt++ = OPT_MSGTYPE; *opt++ = 1; *opt++ = DHCP_DISCOVER;
    *opt++ = OPT_REQLIST; *opt++ = 4;
    *opt++ = OPT_SUBNET; *opt++ = OPT_ROUTER; *opt++ = OPT_DNS; *opt++ = 12;
    /* Hostname */
    const char *hn = "genesisOS";
    *opt++ = OPT_HOSTNAME; *opt++ = 9;
    for (int i=0;i<9;i++) *opt++ = (u8)hn[i];
    *opt++ = OPT_END;

    return (u16)(sizeof(dhcp_pkt_t) - sizeof(pkt->options) +
                 (u16)(opt - pkt->options));
}

static u16 dhcp_build_request(dhcp_pkt_t *pkt, u32 offered_ip, u32 server_ip) {
    dhcp_memset(pkt, 0, sizeof(dhcp_pkt_t));
    pkt->op     = 1;
    pkt->htype  = 1;
    pkt->hlen   = 6;
    pkt->xid    = htonl_d(dhcp.xid);
    pkt->flags  = htons_d(0x8000);
    dhcp_memcpy(pkt->chaddr, dhcp.mac, 6);
    pkt->magic  = htonl_d(DHCP_MAGIC);

    u8 *opt = pkt->options;
    *opt++ = OPT_MSGTYPE; *opt++ = 1; *opt++ = DHCP_REQUEST;
    *opt++ = OPT_REQIP;   *opt++ = 4;
    *opt++ = (u8)(offered_ip>>24); *opt++ = (u8)(offered_ip>>16);
    *opt++ = (u8)(offered_ip>>8);  *opt++ = (u8)(offered_ip);
    *opt++ = OPT_SERVERID; *opt++ = 4;
    *opt++ = (u8)(server_ip>>24); *opt++ = (u8)(server_ip>>16);
    *opt++ = (u8)(server_ip>>8);  *opt++ = (u8)(server_ip);
    *opt++ = OPT_REQLIST; *opt++ = 3;
    *opt++ = OPT_SUBNET; *opt++ = OPT_ROUTER; *opt++ = OPT_DNS;
    *opt++ = OPT_END;

    return (u16)(sizeof(dhcp_pkt_t) - sizeof(pkt->options) +
                 (u16)(opt - pkt->options));
}

/* ---- Разбор DHCP ответа ---- */
static void dhcp_parse_options(const u8 *opts, u16 opts_len,
                                u8 *msg_type_out, u32 *offered_ip,
                                u32 *mask_out, u32 *gw_out,
                                u32 *dns_out, u32 *server_out,
                                u32 *lease_out) {
    u16 i=0;
    while (i<opts_len) {
        u8 opt = opts[i++];
        if (opt==OPT_END) break;
        if (opt==0) continue;
        if (i>=opts_len) break;
        u8 len = opts[i++];
        if (i+len>opts_len) break;
        switch (opt) {
            case OPT_MSGTYPE:
                if (len>=1 && msg_type_out) *msg_type_out=opts[i];
                break;
            case OPT_SUBNET:
                if (len==4 && mask_out)
                    *mask_out=(u32)opts[i]<<24|(u32)opts[i+1]<<16|
                              (u32)opts[i+2]<<8|opts[i+3];
                break;
            case OPT_ROUTER:
                if (len>=4 && gw_out)
                    *gw_out=(u32)opts[i]<<24|(u32)opts[i+1]<<16|
                            (u32)opts[i+2]<<8|opts[i+3];
                break;
            case OPT_DNS:
                if (len>=4 && dns_out)
                    *dns_out=(u32)opts[i]<<24|(u32)opts[i+1]<<16|
                             (u32)opts[i+2]<<8|opts[i+3];
                break;
            case OPT_SERVERID:
                if (len==4 && server_out)
                    *server_out=(u32)opts[i]<<24|(u32)opts[i+1]<<16|
                                (u32)opts[i+2]<<8|opts[i+3];
                break;
            case OPT_LEASE:
                if (len==4 && lease_out)
                    *lease_out=(u32)opts[i]<<24|(u32)opts[i+1]<<16|
                               (u32)opts[i+2]<<8|opts[i+3];
                break;
        }
        i += len;
    }
}

/* ---- Обработчик UDP (вызывается из стека) ---- */
static u32 dhcp_offered_ip = 0;
static u32 dhcp_server_ip  = 0;
static volatile bool dhcp_got_offer = false;
static volatile bool dhcp_got_ack   = false;

void dhcp_process_packet(const u8 *data, u16 len) {
    if (len < (u16)(sizeof(dhcp_pkt_t)-308)) return;
    const dhcp_pkt_t *pkt = (const dhcp_pkt_t*)data;
    if (ntohl_d(pkt->magic) != DHCP_MAGIC) return;
    if (ntohl_d(pkt->xid)   != dhcp.xid)  return;
    if (pkt->op != 2) return;  /* должен быть reply */

    u8  msg_type  = 0;
    u32 mask=0, gw=0, dns=0, server=0, lease=0;
    u32 offered = ntohl_d(pkt->yiaddr);

    const u8 *opts    = pkt->options;
    u16 opts_len = (u16)(len - (u16)(sizeof(dhcp_pkt_t)-308));
    dhcp_parse_options(opts, opts_len, &msg_type, NULL,
                       &mask, &gw, &dns, &server, &lease);

    if (msg_type==DHCP_OFFER && !dhcp_got_offer) {
        dhcp_offered_ip = offered;
        dhcp_server_ip  = server;
        dhcp.netmask    = mask  ? mask  : 0xFFFFFF00u;
        dhcp.gateway    = gw;
        dhcp.dns        = dns;
        dhcp.lease_time = lease ? lease : 86400;
        dhcp_got_offer  = true;
    } else if (msg_type==DHCP_ACK && dhcp_got_offer) {
        dhcp.ip         = offered;
        if (mask)  dhcp.netmask  = mask;
        if (gw)    dhcp.gateway  = gw;
        if (dns)   dhcp.dns      = dns;
        if (lease) dhcp.lease_time = lease;
        dhcp_got_ack = true;
    }
}

/* ---- Главная функция: получить IP по DHCP ---- */
bool dhcp_get_ip(u32 *ip_out, u32 *mask_out, u32 *gw_out) {
    if (!net_available()) return false;

    dhcp_memset(&dhcp, 0, sizeof(dhcp));
    net_get_mac(dhcp.mac);
    dhcp.xid = dhcp_xid();
    dhcp_got_offer = false;
    dhcp_got_ack   = false;

    /* Этап 1: DISCOVER */
    dhcp_pkt_t pkt;
    u16 pkt_len = dhcp_build_discover(&pkt);
    net_send_udp_bcast(68, 67, &pkt, pkt_len);

    /* Ждём OFFER (3 секунды) */
    u32 t_start = ticks_dhcp;
    while (!dhcp_got_offer && (ticks_dhcp - t_start) < 3000) {
        net_tick();
        for (volatile int i=0;i<10000;i++);
        ticks_dhcp++;
    }
    if (!dhcp_got_offer) {
        /* Повторная попытка */
        dhcp.xid = dhcp_xid();
        pkt_len = dhcp_build_discover(&pkt);
        net_send_udp_bcast(68, 67, &pkt, pkt_len);
        t_start = ticks_dhcp;
        while (!dhcp_got_offer && (ticks_dhcp - t_start) < 5000) {
            net_tick();
            for (volatile int i=0;i<10000;i++);
            ticks_dhcp++;
        }
    }
    if (!dhcp_got_offer) return false;

    /* Этап 2: REQUEST */
    pkt_len = dhcp_build_request(&pkt, dhcp_offered_ip, dhcp_server_ip);
    net_send_udp_bcast(68, 67, &pkt, pkt_len);

    t_start = ticks_dhcp;
    while (!dhcp_got_ack && (ticks_dhcp - t_start) < 3000) {
        net_tick();
        for (volatile int i=0;i<10000;i++);
        ticks_dhcp++;
    }
    if (!dhcp_got_ack) return false;

    /* Применяем IP */
    net_set_ip(dhcp.ip, dhcp.netmask, dhcp.gateway);
    dhcp.bound = true;

    if (ip_out)   *ip_out   = dhcp.ip;
    if (mask_out) *mask_out = dhcp.netmask;
    if (gw_out)   *gw_out   = dhcp.gateway;
    return true;
}

/* ---- Tick (вызывается из timer IRQ) ---- */
void dhcp_tick(void) { ticks_dhcp++; }

bool dhcp_is_bound(void) { return dhcp.bound; }
u32  dhcp_get_ip_addr(void) { return dhcp.ip; }
u32  dhcp_get_gateway(void) { return dhcp.gateway; }
u32  dhcp_get_dns(void)     { return dhcp.dns; }
