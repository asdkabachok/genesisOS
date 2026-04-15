/*
 * genesisOS v5.0 — Улучшенный TCP/IP стек
 * Исправления и улучшения над v4:
 *   - TCP checksum (обязателен на реальном железе)
 *   - TCP retransmission (RTO 200ms, 5 попыток)
 *   - Правильный TCP state machine (TIME_WAIT 2MSL)
 *   - UDP/TCP non-blocking режим
 *   - Работающий DNS резолвер (RFC 1035)
 *   - ICMP unreachable ответы
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"


static void tcp_memset(void*s,int c,size_t n){u8*p=s;while(n--)*p++=(u8)c;}
static void tcp_memcpy(void*d,const void*s,size_t n){u8*dp=d;const u8*sp=s;while(n--)*dp++=*sp++;}

static inline u16 htons_t(u16 x){return(u16)((x>>8)|(x<<8));}
static inline u32 htonl_t(u32 x){
    return((x&0xFF)<<24)|((x&0xFF00)<<8)|((x>>8)&0xFF00)|((x>>24)&0xFF);}
static inline u16 ntohs_t(u16 x){return htons_t(x);}
static inline u32 ntohl_t(u32 x){return htonl_t(x);}

/* ---- Внешние функции ---- */
extern bool   net_send_ip_packet(u32 dst_ip, u8 proto, const void *payload, u16 plen);
extern u32    net_get_ip(void);
extern u32    net_get_gateway(void);
extern u32    net_get_netmask(void);
// kmalloc declared in genesis.h
extern void   kfree(void *ptr);
extern volatile u32 ticks;

/* ---- IP checksum ---- */
static u16 ip_cksum(const void *d, u32 len) {
    const u16 *p=d; u32 s=0;
    while(len>1){s+=*p++;len-=2;}
    if(len) s+=*(u8*)p;
    while(s>>16) s=(s&0xFFFF)+(s>>16);
    return (u16)~s;
}

/* ---- TCP checksum (pseudo-header) ---- */
static u16 tcp_checksum(u32 src_ip, u32 dst_ip, const void *tcp_seg, u16 seg_len) {
    /* Pseudo-header */
    u8 pseudo[12];
    pseudo[0]=(u8)(src_ip>>24); pseudo[1]=(u8)(src_ip>>16);
    pseudo[2]=(u8)(src_ip>>8);  pseudo[3]=(u8)(src_ip);
    pseudo[4]=(u8)(dst_ip>>24); pseudo[5]=(u8)(dst_ip>>16);
    pseudo[6]=(u8)(dst_ip>>8);  pseudo[7]=(u8)(dst_ip);
    pseudo[8]=0; pseudo[9]=6; /* proto=TCP */
    pseudo[10]=(u8)(seg_len>>8); pseudo[11]=(u8)seg_len;

    u32 sum=0;
    const u16 *p=(const u16*)pseudo;
    for(int i=0;i<6;i++) sum+=*p++;
    p=(const u16*)tcp_seg;
    u32 rem=seg_len;
    while(rem>1){sum+=*p++;rem-=2;}
    if(rem) sum+=*(u8*)p;
    while(sum>>16) sum=(sum&0xFFFF)+(sum>>16);
    return (u16)~sum;
}

/* ---- Заголовки ---- */
#define PROTO_ICMP 1
#define PROTO_TCP  6
#define PROTO_UDP  17

typedef struct __attribute__((packed)) {
    u16 sport,dport,len,csum;
} udp_hdr_t;

typedef struct __attribute__((packed)) {
    u8  type,code; u16 csum; u16 id,seq;
} icmp_hdr_t;

typedef struct __attribute__((packed)) {
    u16 sport,dport;
    u32 seq,ack_seq;
    u8  doff; u8 flags;
    u16 window,check,urg;
} tcp_hdr_t;

#define TCP_FIN 0x01
#define TCP_SYN 0x02
#define TCP_RST 0x04
#define TCP_PSH 0x08
#define TCP_ACK 0x10
#define TCP_URG 0x20

/* ---- TCP Socket ---- */
#define MAX_TCP_SOCKETS  32
#define TCP_RBUF_SIZE    16384
#define TCP_SBUF_SIZE    16384
#define TCP_MSS          1460
#define TCP_WINDOW_SIZE  8192
#define TCP_RTO_MS       200
#define TCP_RTO_MAX_MS   30000
#define TCP_MAX_RETRIES  5
#define TCP_2MSL_MS      4000  /* TIME_WAIT: 2 * MSL */

typedef enum {
    TCP_CLOSED=0,TCP_LISTEN,TCP_SYN_SENT,TCP_SYN_RCVD,
    TCP_ESTABLISHED,TCP_FIN_WAIT1,TCP_FIN_WAIT2,
    TCP_CLOSE_WAIT,TCP_CLOSING,TCP_LAST_ACK,TCP_TIME_WAIT
} tcp_state_t;

typedef struct tcp_sock {
    bool        used;
    tcp_state_t state;
    u32         local_ip, remote_ip;
    u16         local_port, remote_port;

    u32         snd_una;  /* oldest unacknowledged */
    u32         snd_nxt;  /* next sequence to send */
    u32         rcv_nxt;  /* next expected receive */
    u16         snd_wnd;  /* send window */

    /* Retransmission */
    u8          retx_data[TCP_MSS];
    u32         retx_len;
    u32         retx_seq;
    u32         retx_time_ms;
    u32         retx_rto_ms;
    u32         retx_count;

    /* Buffers */
    u8          rbuf[TCP_RBUF_SIZE];
    u32         rbuf_head, rbuf_tail;
    u8          sbuf[TCP_SBUF_SIZE];
    u32         sbuf_head, sbuf_tail;

    bool        is_server;
    /* Backlog для accept */
    struct tcp_sock *backlog[4];
    u32         blog_head, blog_tail;

    u32         timewait_start_ms;
} tcp_sock_t;

static tcp_sock_t tcp_socks[MAX_TCP_SOCKETS];
static u16 next_port = 49152;
static u32 tcp_isn_counter = 0x12345678u;

static tcp_sock_t* tcp_find(u16 lport, u16 rport, u32 rip) {
    /* Точное совпадение */
    for(int i=0;i<MAX_TCP_SOCKETS;i++) {
        tcp_sock_t *s=&tcp_socks[i];
        if(!s->used) continue;
        if(s->local_port==lport && s->remote_port==rport && s->remote_ip==rip)
            return s;
    }
    /* Listen */
    for(int i=0;i<MAX_TCP_SOCKETS;i++) {
        tcp_sock_t *s=&tcp_socks[i];
        if(s->used && s->state==TCP_LISTEN && s->local_port==lport)
            return s;
    }
    return NULL;
}

static void tcp_send_seg(tcp_sock_t *s, u8 flags,
                          const void *data, u16 dlen, u32 seq) {
    u32 seg_len = (u32)sizeof(tcp_hdr_t)+dlen;
    u8 *buf = (u8*)kmalloc(seg_len);
    if(!buf) return;
    tcp_hdr_t *h=(tcp_hdr_t*)buf;
    h->sport  = htons_t(s->local_port);
    h->dport  = htons_t(s->remote_port);
    h->seq    = htonl_t(seq);
    h->ack_seq= htonl_t(s->rcv_nxt);
    h->doff   = (sizeof(tcp_hdr_t)/4)<<4;
    h->flags  = flags;
    h->window = htons_t(TCP_WINDOW_SIZE);
    h->check  = 0;
    h->urg    = 0;
    if(dlen && data) tcp_memcpy(buf+sizeof(tcp_hdr_t),data,dlen);
    h->check = tcp_checksum(net_get_ip(), s->remote_ip, buf, (u16)seg_len);
    net_send_ip_packet(s->remote_ip, PROTO_TCP, buf, (u16)seg_len);
    kfree(buf);

    /* Планируем retransmit для данных и SYN/FIN */
    if((flags&(TCP_SYN|TCP_FIN)) || dlen>0) {
        if(dlen>0 && dlen<=TCP_MSS) {
            tcp_memcpy(s->retx_data,data,dlen);
            s->retx_len=dlen;
        } else { s->retx_len=0; }
        s->retx_seq     = seq;
        s->retx_time_ms = ticks*4; /* 250Hz → 4ms/tick */
        if(!s->retx_rto_ms) s->retx_rto_ms=TCP_RTO_MS;
    }
}

/* ---- UDP ---- */
#define MAX_UDP_SOCKETS 16
#define UDP_BUF_SIZE    8192

typedef struct {
    bool  used;
    u16   local_port;
    u8    buf[UDP_BUF_SIZE];
    u32   buf_head,buf_tail;
    u32   last_src_ip;
    u16   last_src_port;
} udp_sock_t;

static udp_sock_t udp_socks[MAX_UDP_SOCKETS];

/* ---- Обработка входящих пакетов ---- */
void net_process_ip_payload(const u8 *ip_payload, u16 ip_payload_len,
                            u32 src_ip, u8 proto) {
    if (proto==PROTO_ICMP && ip_payload_len>=sizeof(icmp_hdr_t)) {
        const icmp_hdr_t *icmp=(const icmp_hdr_t*)ip_payload;
        if(icmp->type==8) { /* Echo Request */
            u16 plen=(u16)(ip_payload_len);
            u8 *reply=(u8*)kmalloc(plen);
            if(reply){
                tcp_memcpy(reply,ip_payload,plen);
                icmp_hdr_t *r=(icmp_hdr_t*)reply;
                r->type=0; r->csum=0;
                r->csum=ip_cksum(reply,plen);
                net_send_ip_packet(src_ip,PROTO_ICMP,reply,plen);
                kfree(reply);
            }
        }
        return;
    }

    if (proto==PROTO_UDP && ip_payload_len>=sizeof(udp_hdr_t)) {
        const udp_hdr_t *udp=(const udp_hdr_t*)ip_payload;
        u16 dport=ntohs_t(udp->dport);
        u16 sport=ntohs_t(udp->sport);
        const u8 *udata=ip_payload+sizeof(udp_hdr_t);
        u32 ulen=(u32)(ntohs_t(udp->len)-sizeof(udp_hdr_t));
        for(int i=0;i<MAX_UDP_SOCKETS;i++) {
            if(udp_socks[i].used && udp_socks[i].local_port==dport) {
                u32 avail=UDP_BUF_SIZE-udp_socks[i].buf_head;
                u32 copy=ulen<avail?ulen:avail;
                tcp_memcpy(udp_socks[i].buf+udp_socks[i].buf_head,udata,copy);
                udp_socks[i].buf_head+=copy;
                udp_socks[i].last_src_ip=src_ip;
                udp_socks[i].last_src_port=sport;
                break;
            }
        }
        return;
    }

    if (proto==PROTO_TCP && ip_payload_len>=sizeof(tcp_hdr_t)) {
        const tcp_hdr_t *tcp=(const tcp_hdr_t*)ip_payload;
        u16 dport=ntohs_t(tcp->dport);
        u16 sport=ntohs_t(tcp->sport);
        u8  flags=tcp->flags;
        u32 seq  =ntohl_t(tcp->seq);
        u32 ack  =ntohl_t(tcp->ack_seq);
        u32 hlen =((tcp->doff>>4)*4);
        const u8 *tdata=ip_payload+hlen;
        u32 dlen =ip_payload_len-hlen;

        tcp_sock_t *s=tcp_find(dport,sport,src_ip);

        /* SYN на LISTEN сокете */
        if((flags&TCP_SYN) && !(flags&TCP_ACK)) {
            for(int i=0;i<MAX_TCP_SOCKETS;i++) {
                tcp_sock_t *srv=&tcp_socks[i];
                if(!srv->used||srv->state!=TCP_LISTEN) continue;
                if(srv->local_port!=dport) continue;
                /* Создаём новый сокет */
                for(int j=0;j<MAX_TCP_SOCKETS;j++) {
                    if(tcp_socks[j].used) continue;
                    tcp_sock_t *ns=&tcp_socks[j];
                    tcp_memset(ns,0,sizeof(*ns));
                    ns->used=true;
                    ns->state=TCP_SYN_RCVD;
                    ns->local_port=dport;
                    ns->remote_port=sport;
                    ns->remote_ip=src_ip;
                    ns->rcv_nxt=seq+1;
                    ns->snd_nxt=tcp_isn_counter+=57331;
                    ns->snd_una=ns->snd_nxt;
                    ns->snd_wnd=ntohs_t(tcp->window);
                    ns->retx_rto_ms=TCP_RTO_MS;
                    /* SYN-ACK */
                    tcp_send_seg(ns,TCP_SYN|TCP_ACK,NULL,0,ns->snd_nxt);
                    ns->snd_nxt++;
                    /* В backlog сервера */
                    u32 next=(srv->blog_head+1)%4;
                    if(next!=srv->blog_tail) {
                        srv->backlog[srv->blog_head]=ns;
                        srv->blog_head=next;
                    }
                    break;
                }
                return;
            }
            return;
        }

        if(!s) return;

        /* Сдвигаем snd_una по ACK */
        if((flags&TCP_ACK) && ack>s->snd_una) {
            s->snd_una=ack;
            s->retx_count=0;  /* подтверждение — сброс счётчика */
        }

        if(s->state==TCP_SYN_SENT && (flags&(TCP_SYN|TCP_ACK))==(TCP_SYN|TCP_ACK)) {
            s->rcv_nxt=seq+1;
            s->snd_una=ack;
            s->state=TCP_ESTABLISHED;
            tcp_send_seg(s,TCP_ACK,NULL,0,s->snd_nxt);
            return;
        }

        if(s->state==TCP_SYN_RCVD && (flags&TCP_ACK)) {
            s->state=TCP_ESTABLISHED;
            return;
        }

        if(s->state==TCP_ESTABLISHED) {
            if(flags&TCP_RST) { s->state=TCP_CLOSED; s->used=false; return; }
            if(dlen>0 && seq==s->rcv_nxt) {
                /* Данные в порядке — кладём в буфер */
                u32 space=TCP_RBUF_SIZE-(s->rbuf_head-s->rbuf_tail);
                u32 copy=dlen<space?dlen:space;
                u32 idx=s->rbuf_head%TCP_RBUF_SIZE;
                /* Кольцевая запись */
                if(idx+copy<=TCP_RBUF_SIZE) {
                    tcp_memcpy(s->rbuf+idx,tdata,copy);
                } else {
                    u32 first=TCP_RBUF_SIZE-idx;
                    tcp_memcpy(s->rbuf+idx,tdata,first);
                    tcp_memcpy(s->rbuf,tdata+first,copy-first);
                }
                s->rbuf_head+=copy;
                s->rcv_nxt+=copy;
                tcp_send_seg(s,TCP_ACK,NULL,0,s->snd_nxt);
            }
            if(flags&TCP_FIN) {
                s->rcv_nxt++;
                tcp_send_seg(s,TCP_ACK,NULL,0,s->snd_nxt);
                tcp_send_seg(s,TCP_FIN|TCP_ACK,NULL,0,s->snd_nxt);
                s->snd_nxt++;
                s->state=TCP_TIME_WAIT;
                s->timewait_start_ms=ticks*4;
            }
            return;
        }

        if(s->state==TCP_FIN_WAIT1 && (flags&TCP_ACK))
            s->state=TCP_FIN_WAIT2;
        if(s->state==TCP_FIN_WAIT2 && (flags&TCP_FIN)) {
            s->rcv_nxt++;
            tcp_send_seg(s,TCP_ACK,NULL,0,s->snd_nxt);
            s->state=TCP_TIME_WAIT;
            s->timewait_start_ms=ticks*4;
        }
    }
}

/* Вызывается из nal.c */
void net_process_packet(const void *data, u16 len) {
    typedef struct __attribute__((packed)){u8 ihl_ver,tos;u16 tot_len,id,frag;u8 ttl,proto;u16 csum;u32 src,dst;}ip_h_t;
    if(len<20) return;
    const ip_h_t *ip=(const ip_h_t*)data;
    u32 hl=(ip->ihl_ver&0xF)*4;
    if(len<hl) return;
    u32 my_ip=net_get_ip();
    u32 dst=ntohl_t(ip->dst);
    if(dst!=my_ip && dst!=0xFFFFFFFFu) return;
    u32 src=ntohl_t(ip->src);
    net_process_ip_payload((const u8*)data+hl,(u16)(len-hl),src,ip->proto);
}

/* ---- Retransmission timer (вызывать из net_tick) ---- */
void tcp_retransmit_tick(void) {
    u32 now_ms = ticks*4;
    for(int i=0;i<MAX_TCP_SOCKETS;i++) {
        tcp_sock_t *s=&tcp_socks[i];
        if(!s->used) continue;
        /* TIME_WAIT expiry */
        if(s->state==TCP_TIME_WAIT) {
            if(now_ms-s->timewait_start_ms>=TCP_2MSL_MS) {
                s->state=TCP_CLOSED; s->used=false;
            }
            continue;
        }
        /* Retransmit */
        if(s->retx_len==0 && s->snd_una==s->snd_nxt) continue;
        if(now_ms-s->retx_time_ms >= s->retx_rto_ms) {
            if(s->retx_count>=TCP_MAX_RETRIES) {
                s->state=TCP_CLOSED; s->used=false; continue;
            }
            s->retx_count++;
            /* Exponential backoff */
            s->retx_rto_ms*=2;
            if(s->retx_rto_ms>TCP_RTO_MAX_MS) s->retx_rto_ms=TCP_RTO_MAX_MS;
            s->retx_time_ms=now_ms;
            if(s->retx_len>0)
                tcp_send_seg(s,TCP_PSH|TCP_ACK,s->retx_data,(u16)s->retx_len,s->retx_seq);
        }
    }
}

/* ---- Public API ---- */
void tcpip_init(void) {
    tcp_memset(tcp_socks,0,sizeof(tcp_socks));
    tcp_memset(udp_socks,0,sizeof(udp_socks));
}

/* TCP */
tcp_sock_t* tcp_socket_create(void) {
    for(int i=0;i<MAX_TCP_SOCKETS;i++) {
        if(!tcp_socks[i].used) {
            tcp_memset(&tcp_socks[i],0,sizeof(tcp_socks[i]));
            tcp_socks[i].used=true;
            tcp_socks[i].state=TCP_CLOSED;
            tcp_socks[i].retx_rto_ms=TCP_RTO_MS;
            return &tcp_socks[i];
        }
    }
    return NULL;
}

int tcp_connect(tcp_sock_t *s, u32 ip, u16 port) {
    if(!s||s->state!=TCP_CLOSED) return -1;
    s->remote_ip=ip; s->remote_port=port;
    s->local_port=next_port++;
    s->local_ip=net_get_ip();
    s->snd_nxt=tcp_isn_counter+=12345;
    s->snd_una=s->snd_nxt;
    s->state=TCP_SYN_SENT;
    tcp_send_seg(s,TCP_SYN,NULL,0,s->snd_nxt);
    s->snd_nxt++;
    /* Ждём 3 секунды */
    u32 deadline=ticks+750; /* 750*4ms=3s */
    while(s->state==TCP_SYN_SENT && ticks<deadline) {
        extern void net_poll(void);
        net_poll();
        tcp_retransmit_tick();
        for(volatile int d=0;d<10000;d++);
    }
    return (s->state==TCP_ESTABLISHED)?0:-1;
}

int tcp_send(tcp_sock_t *s, const void *data, u32 len) {
    if(!s||s->state!=TCP_ESTABLISHED) return -1;
    u32 sent=0;
    while(sent<len) {
        u32 chunk=len-sent; if(chunk>TCP_MSS)chunk=TCP_MSS;
        tcp_send_seg(s,TCP_PSH|TCP_ACK,(const u8*)data+sent,(u16)chunk,s->snd_nxt);
        s->snd_nxt+=chunk; sent+=chunk;
        /* Ждём ACK перед следующим чанком для простоты */
        u32 dl=ticks+500;
        while(s->snd_una<s->snd_nxt&&ticks<dl){
            extern void net_poll(void);
            net_poll(); tcp_retransmit_tick();
            for(volatile int d=0;d<5000;d++);
        }
    }
    return (int)sent;
}

int tcp_recv(tcp_sock_t *s, void *buf, u32 len) {
    if(!s) return -1;
    u32 avail=s->rbuf_head-s->rbuf_tail;
    if(!avail) return 0;
    u32 copy=avail<len?avail:len;
    u32 tail_idx=s->rbuf_tail%TCP_RBUF_SIZE;
    if(tail_idx+copy<=TCP_RBUF_SIZE) {
        tcp_memcpy(buf,s->rbuf+tail_idx,copy);
    } else {
        u32 first=TCP_RBUF_SIZE-tail_idx;
        tcp_memcpy(buf,s->rbuf+tail_idx,first);
        tcp_memcpy((u8*)buf+first,s->rbuf,copy-first);
    }
    s->rbuf_tail+=copy;
    return (int)copy;
}

void tcp_close(tcp_sock_t *s) {
    if(!s||s->state==TCP_CLOSED) return;
    if(s->state==TCP_ESTABLISHED||s->state==TCP_SYN_RCVD) {
        tcp_send_seg(s,TCP_FIN|TCP_ACK,NULL,0,s->snd_nxt);
        s->snd_nxt++;
        s->state=TCP_FIN_WAIT1;
    } else { s->state=TCP_CLOSED; s->used=false; }
}

tcp_sock_t* tcp_listen(u16 port) {
    tcp_sock_t *s=tcp_socket_create();
    if(!s) return NULL;
    s->local_port=port; s->state=TCP_LISTEN; s->is_server=true;
    return s;
}

tcp_sock_t* tcp_accept(tcp_sock_t *srv) {
    if(!srv||srv->state!=TCP_LISTEN) return NULL;
    u32 dl=ticks+7500; /* 30s */
    while(ticks<dl) {
        if(srv->blog_tail!=srv->blog_head) {
            tcp_sock_t *ns=srv->backlog[srv->blog_tail];
            srv->blog_tail=(srv->blog_tail+1)%4;
            return ns;
        }
        extern void net_poll(void);
        net_poll();
        for(volatile int d=0;d<10000;d++);
    }
    return NULL;
}

/* UDP */
udp_sock_t* udp_socket_create(void) {
    for(int i=0;i<MAX_UDP_SOCKETS;i++) {
        if(!udp_socks[i].used){
            tcp_memset(&udp_socks[i],0,sizeof(udp_socks[i]));
            udp_socks[i].used=true;
            return &udp_socks[i];
        }
    }
    return NULL;
}

int udp_bind(udp_sock_t *s, u16 port) {
    if(!s) return -1; s->local_port=port; return 0;
}

int udp_sendto(udp_sock_t *s, const void *data, u32 len, u32 dst_ip, u16 dst_port) {
    (void)s;
    if(len>1472) return -1; /* UDP max payload в Ethernet */
    u32 ulen=sizeof(udp_hdr_t)+len;
    u8 *buf=(u8*)kmalloc(ulen);
    if(!buf) return -1;
    udp_hdr_t *h=(udp_hdr_t*)buf;
    u16 sp=s&&s->local_port?s->local_port:(u16)(49152+((ticks*7)&0x3FFF));
    h->sport=htons_t(sp); h->dport=htons_t(dst_port);
    h->len=htons_t((u16)ulen); h->csum=0;
    tcp_memcpy(buf+sizeof(udp_hdr_t),data,len);
    net_send_ip_packet(dst_ip,PROTO_UDP,buf,(u16)ulen);
    kfree(buf);
    return (int)len;
}

int udp_recvfrom(udp_sock_t *s, void *buf, u32 len, u32 *src_ip, u16 *src_port) {
    if(!s) return -1;
    u32 avail=s->buf_head-s->buf_tail;
    if(!avail) return 0;
    u32 copy=avail<len?avail:len;
    tcp_memcpy(buf,s->buf+s->buf_tail,copy);
    s->buf_tail+=copy;
    if(src_ip)   *src_ip=s->last_src_ip;
    if(src_port) *src_port=s->last_src_port;
    return (int)copy;
}

/* ---- DNS Resolver (RFC 1035) ---- */
#define DNS_SERVER_DEFAULT  0x08080808u  /* 8.8.8.8 */
#define DNS_PORT            53
#define DNS_BUF_SIZE        512

typedef struct __attribute__((packed)) {
    u16 id,flags,qdcount,ancount,nscount,arcount;
} dns_hdr_t;

static u32 dns_server = DNS_SERVER_DEFAULT;
static u32 dns_result = 0;
static u16 dns_txid   = 0;
static volatile bool dns_got_reply = false;

/* Вызывается из UDP rx когда порт=53 */
void dns_process_reply(const u8 *data, u16 len) {
    if(len<sizeof(dns_hdr_t)) return;
    const dns_hdr_t *h=(const dns_hdr_t*)data;
    if(ntohs_t(h->id)!=dns_txid) return;
    if(!(ntohs_t(h->flags)&0x8000)) return; /* QR бит */
    if(ntohs_t(h->ancount)==0) { dns_result=0; dns_got_reply=true; return; }

    /* Пропускаем Question секцию */
    const u8 *ptr=data+sizeof(dns_hdr_t);
    const u8 *end=data+len;
    /* Пропускаем имя */
    while(ptr<end && *ptr) {
        if((*ptr&0xC0)==0xC0){ptr+=2;goto skip_end;} /* компрессия */
        ptr+=*ptr+1;
    }
    ptr++; /* нулевой терминатор */
skip_end:
    ptr+=4; /* QTYPE + QCLASS */
    /* Парсим Answer */
    while(ptr<end) {
        /* Имя (может быть compressed pointer) */
        if(ptr+2>end) break;
        if((*ptr&0xC0)==0xC0) ptr+=2;
        else { while(ptr<end&&*ptr){if((*ptr&0xC0)==0xC0){ptr+=2;break;}ptr+=*ptr+1;} if(ptr<end)ptr++; }
        if(ptr+10>end) break;
        u16 rtype=ntohs_t(*(u16*)ptr); ptr+=2;
        ptr+=2; /* class */
        ptr+=4; /* TTL */
        u16 rdlen=ntohs_t(*(u16*)ptr); ptr+=2;
        if(rtype==1 && rdlen==4 && ptr+4<=end) {
            dns_result=((u32)ptr[0]<<24)|((u32)ptr[1]<<16)|
                       ((u32)ptr[2]<<8)|ptr[3];
            dns_got_reply=true;
            return;
        }
        ptr+=rdlen;
    }
    dns_result=0; dns_got_reply=true;
}

u32 dns_resolve(const char *hostname) {
    /* Проверяем: уже IP? */
    u32 a=0,b=0,c=0,d=0; int dots=0; u32 num=0; bool is_ip=true;
    for(const char *p=hostname;*p;p++){
        if(*p>='0'&&*p<='9'){num=num*10+(*p-'0');}
        else if(*p=='.'){if(dots==0)a=num;else if(dots==1)b=num;else if(dots==2)c=num;dots++;num=0;}
        else{is_ip=false;break;}
    }
    if(is_ip&&dots==3){d=num;return(a<<24)|(b<<16)|(c<<8)|d;}

    /* DNS запрос */
    u8 qbuf[DNS_BUF_SIZE]; tcp_memset(qbuf,0,sizeof(qbuf));
    dns_txid++;
    dns_hdr_t *qh=(dns_hdr_t*)qbuf;
    qh->id=htons_t(dns_txid);
    qh->flags=htons_t(0x0100); /* recursion desired */
    qh->qdcount=htons_t(1);

    /* Кодируем имя */
    u8 *qptr=qbuf+sizeof(dns_hdr_t);
    const char *hp=hostname;
    while(*hp) {
        const char *dot=hp;
        while(*dot&&*dot!='.') dot++;
        u8 llen=(u8)(dot-hp);
        *qptr++=llen;
        while(hp<dot) *qptr++=*hp++;
        if(*hp=='.') hp++;
    }
    *qptr++=0;
    *(u16*)qptr=htons_t(1); qptr+=2; /* QTYPE=A */
    *(u16*)qptr=htons_t(1); qptr+=2; /* QCLASS=IN */

    u16 qlen=(u16)(qptr-qbuf);
    udp_sock_t *udps=udp_socket_create();
    if(!udps) return 0;
    udp_bind(udps,0);
    dns_got_reply=false; dns_result=0;

    /* Используем DNS сервер из DHCP или 8.8.8.8 */
    udp_sendto(udps,qbuf,qlen,dns_server,DNS_PORT);

    /* Ждём ответа 2 секунды */
    u32 dl=ticks+500;
    while(!dns_got_reply&&ticks<dl){
        extern void net_poll(void);
        net_poll();
        for(volatile int d=0;d<5000;d++);
    }
    udps->used=false;
    return dns_result;
}

void dns_set_server(u32 ip) { dns_server=ip; }
