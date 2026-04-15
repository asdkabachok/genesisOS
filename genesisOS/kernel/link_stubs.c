/*
 * genesisOS — kernel/link_stubs.c
 *
 * Минимальные заглушки для символов которые упомянуты в высокоуровневом коде
 * (socket API, in-kernel malloc) но чьи настоящие реализации не были
 * закончены AI-генератором. Существуют чтобы линкер смог собрать ELF.
 * При вызове из работающего ядра возвращают ошибку / NULL.
 */

#include "../include/genesis/genesis.h"

/* ---- In-kernel malloc shim ----
 * string_impl.c::strdup() вызывает malloc(). Реальный аллокатор ядра — kmalloc()
 * в kernel.c. Маршрутизируем malloc() -> kmalloc() чтобы ядро линковалось
 * а strdup() реально работал в рантайме. */
void *malloc(size_t size) {
    return kmalloc(size);
}

/* ---- Socket API shims ----
 * kernel.c::syscall_dispatch ссылается на ksocket/ksend/kconnect/krecv.
 * Должны были жить в kernel/net/socket.c но там реализованы только
 * socket_open/socket_connect/... Возвращаем -1. */
int ksocket(int domain, int type, int proto) {
    (void)domain; (void)type; (void)proto;
    return -1;
}

int kconnect(int fd, u32 ip, u16 port) {
    (void)fd; (void)ip; (void)port;
    return -1;
}

int ksend(int fd, const void *buf, u32 len) {
    (void)fd; (void)buf; (void)len;
    return -1;
}

int krecv(int fd, void *buf, u32 len) {
    (void)fd; (void)buf; (void)len;
    return -1;
}

/* ---- udp_send shim ----
 * kernel/net/socket.c ссылается на udp_send() с сигнатурой:
 *   int udp_send(u32 dst_ip, u16 dst_port, u16 src_port, const void *data, size_t len)
 * Реальный UDP путь — udp_sendto() в tcpip.c. */
int udp_send(u32 dst_ip, u16 dst_port, u16 src_port, const void *data, size_t len) {
    (void)dst_ip; (void)dst_port; (void)src_port; (void)data; (void)len;
    return -1;
}

/* ---- network_get_ip shim ----
 * network.c исключён из линковки из-за дублирования network_send_frame с nal.c.
 * Заглушка возвращает 0.0.0.0. */
u32 network_get_ip(void) { return 0; }
