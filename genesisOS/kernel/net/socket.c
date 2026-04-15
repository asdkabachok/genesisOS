/*
 * genesisOS - Socket API
 * BSD-подобный сокетный интерфейс поверх UDP/TCP
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"



/* ---- Хелперы ---- */
static void sk_memset(void *s, int c, size_t n){ u8*p=s; while(n--)*p++=(u8)c; }
static void sk_memcpy(void *d, const void *s, size_t n){
    u8*dp=d; const u8*sp=s; while(n--)*dp++=*sp++; }

/* ---- Константы ---- */
#define SOCK_STREAM  1
#define SOCK_DGRAM   2
#define AF_INET      2

#define MAX_SOCKETS   16
#define SOCK_RXBUF    4096   /* буфер приёма на сокет */

/* ---- Дескриптор сокета ---- */
typedef enum {
    SOCK_FREE    = 0,
    SOCK_CREATED = 1,
    SOCK_BOUND   = 2,
    SOCK_CONNECTED = 3,
    SOCK_LISTENING = 4,
    SOCK_CLOSED  = 5
} sock_state_t;

typedef struct {
    int         fd;
    int         type;          /* SOCK_STREAM / SOCK_DGRAM */
    sock_state_t state;
    u32         local_ip;
    u16         local_port;
    u32         remote_ip;
    u16         remote_port;
    /* Кольцевой буфер приёма */
    u8          rxbuf[SOCK_RXBUF];
    u32         rx_head;
    u32         rx_tail;
} socket_t;

static socket_t sockets[MAX_SOCKETS];

/* Счётчик для авто-присваивания ephemeral портов */
static u16 ephemeral_port = 49152;

/* Внешние функции */
extern int udp_send(u32 dst_ip, u16 dst_port, u16 src_port,
                    const void *data, size_t len);
extern u32 network_get_ip(void);

/* ---- Инициализация ---- */
void socket_init(void) {
    sk_memset(sockets, 0, sizeof(sockets));
    for (int i = 0; i < MAX_SOCKETS; i++) {
        sockets[i].fd    = i;
        sockets[i].state = SOCK_FREE;
    }
    ephemeral_port = 49152;
}

/* ---- Создать сокет ---- */
int socket_open(int type) {
    if (type != SOCK_STREAM && type != SOCK_DGRAM) return -1;
    for (int i = 0; i < MAX_SOCKETS; i++) {
        if (sockets[i].state == SOCK_FREE) {
            sk_memset(&sockets[i], 0, sizeof(socket_t));
            sockets[i].fd       = i;
            sockets[i].type     = type;
            sockets[i].state    = SOCK_CREATED;
            sockets[i].local_ip = network_get_ip();
            return i;
        }
    }
    return -1; /* нет свободных */
}

/* ---- Привязать к порту ---- */
int socket_bind(int fd, u32 ip, u16 port) {
    if (fd < 0 || fd >= MAX_SOCKETS) return -9;  /* EBADF */
    if (sockets[fd].state == SOCK_FREE) return -9;
    /* Проверить, не занят ли порт */
    for (int i = 0; i < MAX_SOCKETS; i++) {
        if (i == fd) continue;
        if (sockets[i].state >= SOCK_BOUND &&
            sockets[i].local_port == port)
            return -98; /* EADDRINUSE */
    }
    sockets[fd].local_ip   = ip ? ip : network_get_ip();
    sockets[fd].local_port = port;
    sockets[fd].state      = SOCK_BOUND;
    return 0;
}

/* ---- Подключиться (TCP) ---- */
int socket_connect(int fd, u32 ip, u16 port) {
    if (fd < 0 || fd >= MAX_SOCKETS) return -9;
    socket_t *s = &sockets[fd];
    if (s->state == SOCK_FREE) return -9;

    s->remote_ip   = ip;
    s->remote_port = port;

    /* Назначить ephemeral порт если не bound */
    if (!s->local_port) {
        s->local_port = ephemeral_port++;
        if (ephemeral_port == 0) ephemeral_port = 49152;
    }

    if (s->type == SOCK_DGRAM) {
        /* UDP — соединение без рукопожатия */
        s->state = SOCK_CONNECTED;
        return 0;
    }

    /* TCP — SYN */
    /* В текущей реализации просто помечаем как подключённый.
     * Полный TCP handshake требует конечного автомата и таймеров. */
    s->state = SOCK_CONNECTED;
    return 0; /* упрощённая реализация */
}

/* ---- Отправить данные ---- */
int socket_send(int fd, const void *data, size_t len) {
    if (fd < 0 || fd >= MAX_SOCKETS) return -9;
    socket_t *s = &sockets[fd];
    if (s->state != SOCK_CONNECTED) return -107; /* ENOTCONN */
    if (!data || len == 0) return 0;

    if (s->type == SOCK_DGRAM) {
        return udp_send(s->remote_ip, s->remote_port,
                        s->local_port, data, len);
    }
    /* TCP send — заглушка (требует реализации сегментации) */
    return -38; /* ENOSYS */
}

/* ---- Отправить на адрес (UDP, без connect) ---- */
int socket_sendto(int fd, const void *data, size_t len,
                  u32 dst_ip, u16 dst_port) {
    if (fd < 0 || fd >= MAX_SOCKETS) return -9;
    socket_t *s = &sockets[fd];
    if (s->state == SOCK_FREE) return -9;
    if (s->type != SOCK_DGRAM) return -91; /* EPROTOTYPE */

    if (!s->local_port) {
        s->local_port = ephemeral_port++;
        if (ephemeral_port == 0) ephemeral_port = 49152;
    }
    return udp_send(dst_ip, dst_port, s->local_port, data, len);
}

/* ---- Принять данные из RX буфера ---- */
int socket_recv(int fd, void *buf, size_t len) {
    if (fd < 0 || fd >= MAX_SOCKETS) return -9;
    socket_t *s = &sockets[fd];
    if (s->state == SOCK_FREE) return -9;
    if (!buf || len == 0) return 0;

    u8 *dst = (u8 *)buf;
    u32 read = 0;
    while (read < (u32)len && s->rx_head != s->rx_tail) {
        dst[read++] = s->rxbuf[s->rx_tail];
        s->rx_tail  = (s->rx_tail + 1) % SOCK_RXBUF;
    }
    return (int)read;
}

/* ---- Поместить данные в RX буфер сокета (вызывается из tcpip.c) ---- */
int socket_push_rx(int fd, const u8 *data, u16 len) {
    if (fd < 0 || fd >= MAX_SOCKETS) return -1;
    socket_t *s = &sockets[fd];
    if (s->state == SOCK_FREE) return -1;

    for (u16 i = 0; i < len; i++) {
        u32 next = (s->rx_head + 1) % SOCK_RXBUF;
        if (next == s->rx_tail) break; /* буфер полон */
        s->rxbuf[s->rx_head] = data[i];
        s->rx_head = next;
    }
    return 0;
}

/* ---- Найти сокет по локальному порту ---- */
int socket_find_by_port(u16 port) {
    for (int i = 0; i < MAX_SOCKETS; i++)
        if (sockets[i].state >= SOCK_BOUND &&
            sockets[i].local_port == port)
            return i;
    return -1;
}

/* ---- Закрыть сокет ---- */
void socket_close(int fd) {
    if (fd < 0 || fd >= MAX_SOCKETS) return;
    sk_memset(&sockets[fd], 0, sizeof(socket_t));
    sockets[fd].fd    = fd;
    sockets[fd].state = SOCK_FREE;
}

/* ---- Статус ---- */
bool socket_is_open(int fd) {
    if (fd < 0 || fd >= MAX_SOCKETS) return false;
    return sockets[fd].state != SOCK_FREE;
}

u32 socket_rx_available(int fd) {
    if (fd < 0 || fd >= MAX_SOCKETS) return 0;
    socket_t *s = &sockets[fd];
    return (s->rx_head - s->rx_tail + SOCK_RXBUF) % SOCK_RXBUF;
}
