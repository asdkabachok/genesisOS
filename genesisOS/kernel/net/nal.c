/*
 * genesisOS v6.0 — Network Abstraction Layer (NAL) — Полная поддержка железа
 *
 * Порядок определения NIC:
 *   1. Intel I219/I225/I226  (все современные Intel ПК/ноутбуки 2015-2024)
 *   2. Intel E1000/E1000E    (старые Intel, QEMU default)
 *   3. Realtek RTL8169/8168  (бюджетные ПК/ноутбуки, самые распространённые)
 *   4. VirtIO-Net            (QEMU/KVM/VirtualBox/VMware virtio)
 *   5. Realtek RTL8139       (старые ПК, QEMU legacy)
 *   6. AMD PCNet32           (VirtualBox default, старые ПК)
 *   7. VMware VMXNET3        (VMware гости)
 *
 * Сеть: ARP, IP, UDP/TCP, DHCP клиент
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"


static inline u16 htons_n(u16 x){return(u16)((x>>8)|(x<<8));}
static inline u32 htonl_n(u32 x){
    return((x&0xFF)<<24)|((x&0xFF00)<<8)|((x>>8)&0xFF00)|((x>>24)&0xFF);}

static void nal_memset(void*s,int c,size_t n){u8*p=s;while(n--)*p++=(u8)c;}
static void nal_memcpy(void*d,const void*s,size_t n){u8*dp=d;const u8*sp=s;while(n--)*dp++=*sp++;}

/* Intel I219/I225/I226 (IGC) */
extern bool igc_init(void);
extern bool igc_ready(void);
extern bool igc_link_up(void);
extern bool igc_send(const void *data, u16 len);
extern void igc_poll(void);
extern void igc_get_mac(u8 *out);
extern void igc_set_rx_callback(void(*)(const u8*,u16));
extern const char* igc_chip_name(void);

/* Intel E1000 */
extern bool e1000_init(void);
extern bool e1000_ready(void);
extern bool e1000_link_up(void);
extern bool e1000_send(const void *data, u16 len);
extern void e1000_poll(void);
extern void e1000_get_mac(u8 *out);
extern void e1000_set_rx_callback(void(*)(const u8*,u16));

/* Realtek RTL8169/8168/8111 */
extern bool rtl8169_init(void);
extern bool rtl8169_ready(void);
extern bool rtl8169_link_up(void);
extern bool rtl8169_send(const void *data, u16 len);
extern void rtl8169_poll(void);
extern void rtl8169_get_mac(u8 *out);
extern void rtl8169_set_rx_callback(void(*)(const u8*,u16));
extern const char* rtl8169_chip_name(void);

/* VirtIO-Net */
extern bool virtio_net_init(void);
extern bool virtio_net_ready(void);
extern bool virtio_net_link_up(void);
extern bool virtio_net_send(const void *data, u16 len);
extern void virtio_net_poll(void);
extern void virtio_net_get_mac(u8 *out);
extern void virtio_net_set_rx_cb(void(*)(const u8*,u16));

/* Realtek RTL8139 */
extern void rtl8139_init(void);
extern bool rtl8139_ready(void);
extern bool rtl8139_link_up(void);
extern bool rtl8139_send(const void *data, u16 len);
extern void rtl8139_poll(void);
extern void rtl8139_get_mac(u8 *out);
extern void rtl8139_set_rx_callback(void(*)(const u8*,u16));

/* AMD PCNet32 */
extern bool pcnet32_init(void);
extern bool pcnet32_ready(void);
extern bool pcnet32_link_up(void);
extern bool pcnet32_send(const void *data, u16 len);
extern void pcnet32_poll(void);
extern void pcnet32_get_mac(u8 *out);
extern void pcnet32_set_rx_callback(void(*)(const u8*,u16));

/* VMware VMXNET3 */
extern bool vmxnet3_init(void);
extern bool vmxnet3_ready(void);
extern bool vmxnet3_link_up(void);
extern bool vmxnet3_send(const void *data, u16 len);
extern void vmxnet3_poll(void);
extern void vmxnet3_get_mac(u8 *out);
extern void vmxnet3_set_rx_callback(void(*)(const u8*,u16));

/* DHCP */
extern bool dhcp_get_ip(u32*,u32*,u32*);
extern void dhcp_process_packet(const u8*, u16);
extern void dhcp_tick(void);
extern bool dhcp_is_bound(void);

/* TCP/IP */
extern void net_process_packet(const void *data, u16 len);

typedef enum {
    NIC_NONE=0, NIC_IGC=1, NIC_E1000=2, NIC_RTL8169=3,
    NIC_VIRTIO=4, NIC_RTL8139=5, NIC_PCNET32=6, NIC_VMXNET3=7,
} nic_type_t;

static nic_type_t active_nic = NIC_NONE;
static bool       net_up_nal = false;
static u8         nal_mac[6];
static u32        nal_ip=0, nal_mask=0xFFFFFF00u, nal_gateway=0;
static u8         tx_frame[1520];

#define ARP_CACHE_SZ 64
typedef struct { u32 ip; u8 mac[6]; bool valid; } arp_ent_t;
static arp_ent_t arp_cache[ARP_CACHE_SZ];
static u32 arp_evict=0;

static arp_ent_t* arp_find(u32 ip){
    for(int i=0;i<ARP_CACHE_SZ;i++)
        if(arp_cache[i].valid&&arp_cache[i].ip==ip)return&arp_cache[i];
    return 0;}
static void arp_insert(u32 ip,const u8*mac){
    arp_ent_t*e=arp_find(ip);
    if(!e){e=&arp_cache[arp_evict++%ARP_CACHE_SZ];e->ip=ip;e->valid=true;}
    nal_memcpy(e->mac,mac,6);}

#define ETH_ARP 0x0806
#define ETH_IP  0x0800
#define ARP_REQ 1
#define ARP_REP 2

typedef struct __attribute__((packed)){u8 dst[6];u8 src[6];u16 type;}eth_hdr_t;
typedef struct __attribute__((packed)){
    u16 htype,ptype;u8 hlen,plen;u16 op;
    u8 sha[6];u32 spa;u8 tha[6];u32 tpa;}arp_hdr_t;
typedef struct __attribute__((packed)){
    u8 ihl_ver,tos;u16 tot_len,id,frag;u8 ttl,proto;u16 csum;u32 src,dst;}ip_hdr_t;
typedef struct __attribute__((packed)){u16 sport,dport,len,csum;}udp_hdr_t;

static u16 ip_cksum(const void*d,u32 len){
    const u16*p=d;u32 s=0;
    while(len>1){s+=*p++;len-=2;}
    if(len)s+=*(u8*)p;
    while(s>>16)s=(s&0xFFFF)+(s>>16);
    return(u16)~s;}

static u32 nal_ip_id=0;

bool net_send_raw(const void *data, u16 len) {
    if (!net_up_nal) return false;
    switch(active_nic){
        case NIC_IGC:     return igc_send(data,len);
        case NIC_E1000:   return e1000_send(data,len);
        case NIC_RTL8169: return rtl8169_send(data,len);
        case NIC_VIRTIO:  return virtio_net_send(data,len);
        case NIC_RTL8139: return rtl8139_send(data,len);
        case NIC_PCNET32: return pcnet32_send(data,len);
        case NIC_VMXNET3: return vmxnet3_send(data,len);
        default: return false;
    }
}

void net_poll(void) {
    if (!net_up_nal) return;
    switch(active_nic){
        case NIC_IGC:     igc_poll();        break;
        case NIC_E1000:   e1000_poll();      break;
        case NIC_RTL8169: rtl8169_poll();    break;
        case NIC_VIRTIO:  virtio_net_poll(); break;
        case NIC_RTL8139: rtl8139_poll();    break;
        case NIC_PCNET32: pcnet32_poll();    break;
        case NIC_VMXNET3: vmxnet3_poll();    break;
        default: break;
    }
}

static void nal_rx_handler(const u8 *data, u16 len) {
    if(len<sizeof(eth_hdr_t))return;
    const eth_hdr_t*eth=(const eth_hdr_t*)data;
    u16 type=htons_n(eth->type);
    const u8*payload=data+sizeof(eth_hdr_t);
    u16 plen=(u16)(len-sizeof(eth_hdr_t));

    if(type==ETH_ARP&&plen>=(u16)sizeof(arp_hdr_t)){
        const arp_hdr_t*a=(const arp_hdr_t*)payload;
        arp_insert(htonl_n(a->spa),a->sha);
        if(htons_n(a->op)==ARP_REQ&&htonl_n(a->tpa)==nal_ip){
            eth_hdr_t*re=(eth_hdr_t*)tx_frame;
            nal_memcpy(re->dst,eth->src,6);nal_memcpy(re->src,nal_mac,6);
            re->type=htons_n(ETH_ARP);
            arp_hdr_t*ra=(arp_hdr_t*)(tx_frame+sizeof(eth_hdr_t));
            ra->htype=htons_n(1);ra->ptype=htons_n(0x0800);
            ra->hlen=6;ra->plen=4;ra->op=htons_n(ARP_REP);
            nal_memcpy(ra->sha,nal_mac,6);ra->spa=htonl_n(nal_ip);
            nal_memcpy(ra->tha,a->sha,6);ra->tpa=a->spa;
            net_send_raw(tx_frame,(u16)(sizeof(eth_hdr_t)+sizeof(arp_hdr_t)));}
        return;}

    if(type==ETH_IP&&plen>=(u16)sizeof(ip_hdr_t)){
        const ip_hdr_t*iph=(const ip_hdr_t*)payload;
        u32 ip_hl=(iph->ihl_ver&0xF)*4;
        if(iph->proto==17&&plen>=(u16)(ip_hl+sizeof(udp_hdr_t))){
            const udp_hdr_t*udp=(const udp_hdr_t*)(payload+ip_hl);
            if(htons_n(udp->dport)==68){
                const u8*dd=payload+ip_hl+sizeof(udp_hdr_t);
                u16 dl=(u16)(htons_n(udp->len)-sizeof(udp_hdr_t));
                dhcp_process_packet(dd,dl);}}
        net_process_packet(data,len);}
}

static void nal_set_rx_callback(void){
    switch(active_nic){
        case NIC_IGC:     igc_set_rx_callback(nal_rx_handler);     break;
        case NIC_E1000:   e1000_set_rx_callback(nal_rx_handler);   break;
        case NIC_RTL8169: rtl8169_set_rx_callback(nal_rx_handler); break;
        case NIC_VIRTIO:  virtio_net_set_rx_cb(nal_rx_handler);    break;
        case NIC_RTL8139: rtl8139_set_rx_callback(nal_rx_handler); break;
        case NIC_PCNET32: pcnet32_set_rx_callback(nal_rx_handler); break;
        case NIC_VMXNET3: vmxnet3_set_rx_callback(nal_rx_handler); break;
        default:break;
    }
}

static void nal_fetch_mac(void){
    switch(active_nic){
        case NIC_IGC:     igc_get_mac(nal_mac);        break;
        case NIC_E1000:   e1000_get_mac(nal_mac);      break;
        case NIC_RTL8169: rtl8169_get_mac(nal_mac);    break;
        case NIC_VIRTIO:  virtio_net_get_mac(nal_mac); break;
        case NIC_RTL8139: rtl8139_get_mac(nal_mac);    break;
        case NIC_PCNET32: pcnet32_get_mac(nal_mac);    break;
        case NIC_VMXNET3: vmxnet3_get_mac(nal_mac);    break;
        default:break;
    }
}

bool net_send_udp_bcast(u16 src_port,u16 dst_port,const void*payload,u16 plen){
    static const u8 bcast[6]={0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
    u16 total=(u16)(sizeof(eth_hdr_t)+sizeof(ip_hdr_t)+sizeof(udp_hdr_t)+plen);
    if(total>1514)return false;
    u8*f=tx_frame;
    eth_hdr_t*eth=(eth_hdr_t*)f;
    nal_memcpy(eth->dst,bcast,6);nal_memcpy(eth->src,nal_mac,6);
    eth->type=htons_n(ETH_IP);
    ip_hdr_t*ip=(ip_hdr_t*)(f+sizeof(eth_hdr_t));
    ip->ihl_ver=0x45;ip->tos=0;
    ip->tot_len=htons_n((u16)(sizeof(ip_hdr_t)+sizeof(udp_hdr_t)+plen));
    ip->id=htons_n((u16)(nal_ip_id++));ip->frag=0;ip->ttl=64;ip->proto=17;
    ip->csum=0;ip->src=0;ip->dst=0xFFFFFFFFu;
    ip->csum=ip_cksum(ip,sizeof(ip_hdr_t));
    udp_hdr_t*udp=(udp_hdr_t*)(f+sizeof(eth_hdr_t)+sizeof(ip_hdr_t));
    udp->sport=htons_n(src_port);udp->dport=htons_n(dst_port);
    udp->len=htons_n((u16)(sizeof(udp_hdr_t)+plen));udp->csum=0;
    nal_memcpy(f+sizeof(eth_hdr_t)+sizeof(ip_hdr_t)+sizeof(udp_hdr_t),payload,plen);
    return net_send_raw(tx_frame,total);
}

void net_init(void) {
    net_up_nal=false; active_nic=NIC_NONE;
    nal_memset(arp_cache,0,sizeof(arp_cache)); nal_ip=0;

    if(igc_init())           active_nic=NIC_IGC;
    else if(e1000_init())    active_nic=NIC_E1000;
    else if(rtl8169_init())  active_nic=NIC_RTL8169;
    else if(virtio_net_init()) active_nic=NIC_VIRTIO;
    else {
        rtl8139_init();
        if(rtl8139_ready())     active_nic=NIC_RTL8139;
        else if(pcnet32_init()) active_nic=NIC_PCNET32;
        else if(vmxnet3_init()) active_nic=NIC_VMXNET3;
    }

    if(active_nic==NIC_NONE)return;
    nal_fetch_mac(); nal_set_rx_callback(); net_up_nal=true;

    nal_ip      = htonl_n(0x0A00020F);
    nal_mask    = htonl_n(0xFFFFFF00u);
    nal_gateway = htonl_n(0x0A000202u);

    u32 got_ip=0,got_mask=0,got_gw=0;
    if(dhcp_get_ip(&got_ip,&got_mask,&got_gw)){
        nal_ip=got_ip;nal_mask=got_mask;nal_gateway=got_gw;}
}

void net_set_ready(bool v,const u8 mac[6]){net_up_nal=v;if(v&&mac)nal_memcpy(nal_mac,mac,6);}
bool net_available(void)   {return net_up_nal;}
void net_get_mac(u8 mac[6]){nal_memcpy(mac,nal_mac,6);}
u32  net_get_ip(void)      {return nal_ip;}
u32  net_get_gateway(void) {return nal_gateway;}
u32  net_get_netmask(void) {return nal_mask;}
void net_set_ip(u32 ip,u32 mask,u32 gw){nal_ip=ip;nal_mask=mask;nal_gateway=gw;}
void net_tick(void){net_poll();dhcp_tick();}

bool net_arp_lookup(u32 ip,u8*mac_out){
    arp_ent_t*e=arp_find(ip);if(!e)return false;
    nal_memcpy(mac_out,e->mac,6);return true;}

void net_arp_send_request(u32 target_ip){
    static const u8 bcast[6]={0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
    eth_hdr_t*eth=(eth_hdr_t*)tx_frame;
    nal_memcpy(eth->dst,bcast,6);nal_memcpy(eth->src,nal_mac,6);
    eth->type=htons_n(ETH_ARP);
    arp_hdr_t*a=(arp_hdr_t*)(tx_frame+sizeof(eth_hdr_t));
    a->htype=htons_n(1);a->ptype=htons_n(0x0800);
    a->hlen=6;a->plen=4;a->op=htons_n(ARP_REQ);
    nal_memcpy(a->sha,nal_mac,6);a->spa=htonl_n(nal_ip);
    nal_memset(a->tha,0,6);a->tpa=htonl_n(target_ip);
    net_send_raw(tx_frame,(u16)(sizeof(eth_hdr_t)+sizeof(arp_hdr_t)));}

bool net_send_ip_packet(u32 dst_ip,u8 proto,const void*payload,u16 plen){
    if(!net_up_nal)return false;
    u8 dst_mac[6];
    u32 next_hop=dst_ip;
    if((dst_ip&nal_mask)!=(nal_ip&nal_mask))next_hop=nal_gateway;
    if(!net_arp_lookup(next_hop,dst_mac)){net_arp_send_request(next_hop);return false;}
    u16 total=(u16)(sizeof(eth_hdr_t)+sizeof(ip_hdr_t)+plen);
    eth_hdr_t*eth=(eth_hdr_t*)tx_frame;
    nal_memcpy(eth->dst,dst_mac,6);nal_memcpy(eth->src,nal_mac,6);
    eth->type=htons_n(ETH_IP);
    ip_hdr_t*ip=(ip_hdr_t*)(tx_frame+sizeof(eth_hdr_t));
    ip->ihl_ver=0x45;ip->tos=0;
    ip->tot_len=htons_n((u16)(sizeof(ip_hdr_t)+plen));
    ip->id=htons_n((u16)(nal_ip_id++));ip->frag=0;ip->ttl=64;ip->proto=proto;
    ip->csum=0;ip->src=htonl_n(nal_ip);ip->dst=htonl_n(dst_ip);
    ip->csum=ip_cksum(ip,sizeof(ip_hdr_t));
    nal_memcpy(tx_frame+sizeof(eth_hdr_t)+sizeof(ip_hdr_t),payload,plen);
    return net_send_raw(tx_frame,total);}

bool network_send_frame(const u8*dm,u16 et,const void*p,u16 l){
    if(!net_up_nal)return false;
    eth_hdr_t*e=(eth_hdr_t*)tx_frame;
    nal_memcpy(e->dst,dm,6);nal_memcpy(e->src,nal_mac,6);
    e->type=htons_n(et);
    nal_memcpy(tx_frame+sizeof(eth_hdr_t),p,l);
    return net_send_raw(tx_frame,(u16)(sizeof(eth_hdr_t)+l));}

const char* net_get_driver_name(void){
    switch(active_nic){
        case NIC_IGC:     return igc_chip_name();
        case NIC_E1000:   return "Intel E1000/E1000E";
        case NIC_RTL8169: return rtl8169_chip_name();
        case NIC_VIRTIO:  return "VirtIO-Net";
        case NIC_RTL8139: return "Realtek RTL8139";
        case NIC_PCNET32: return "AMD PCNet32";
        case NIC_VMXNET3: return "VMware VMXNET3";
        default:          return "None";
    }}

bool net_link_up(void){
    switch(active_nic){
        case NIC_IGC:     return igc_link_up();
        case NIC_E1000:   return e1000_link_up();
        case NIC_RTL8169: return rtl8169_link_up();
        case NIC_VIRTIO:  return virtio_net_link_up();
        case NIC_RTL8139: return rtl8139_link_up();
        case NIC_PCNET32: return pcnet32_link_up();
        case NIC_VMXNET3: return vmxnet3_link_up();
        default:          return false;
    }}
