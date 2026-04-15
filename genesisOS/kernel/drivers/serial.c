/*
 * genesisOS - Serial Driver
 * Драйвер последовательного порта
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"


// Порты COM-портов
#define COM1_BASE  0x3F8
#define COM2_BASE  0x2F8
#define COM3_BASE  0x3E8
#define COM4_BASE  0x2E8

// Регистры UART
#define UART_RX    0  // Receive Buffer (Read)
#define UART_TX    0  // Transmit Buffer (Write)
#define UART_DLL   0  // Divisor Latch LSB
#define UART_DLM   1  // Divisor Latch MSB
#define UART_IER   1  // Interrupt Enable
#define UART_IIR   2  // Interrupt ID
#define UART_FCR   2  // FIFO Control
#define UART_LCR   3  // Line Control
#define UART_MCR   4  // Modem Control
#define UART_LSR   5  // Line Status
#define UART_MSR   6  // Modem Status
#define UART_SR    7  // Scratch Register

// Биты Line Status Register
#define UART_LSR_DATA_READY    0x01
#define UART_LSR_OVERRUN_ERROR 0x02
#define UART_LSR_PARITY_ERROR  0x04
#define UART_LSR_FRAMING_ERROR 0x08
#define UART_LSR_BREAK_INT     0x10
#define UART_LSR_TX_EMPTY      0x20
#define UART__LSR_TX_EMPTY2    0x40
#define UART_LSR_FIFO_ERROR    0x80

// Глобальные переменные
static u16 serial_base = COM1_BASE;
static bool serial_initialized = false;

// Инициализация последовательного порта
void serial_init(u16 base) {
    serial_base = base;
    
    // Отключение прерываний
    outb(base + UART_IER, 0x00);
    
    // Установка скорости 115200 (DLL = 1)
    outb(base + UART_LCR, 0x80);    // DLAB = 1
    outb(base + UART_DLL, 0x01);     // 115200
    outb(base + UART_DLM, 0x00);
    
    // 8 бит данных, 1 стоп-бит, без паритета
    outb(base + UART_LCR, 0x03);
    
    // Включение FIFO
    outb(base + UART_FCR, 0xC7);
    
    // Выходной сигнал DTR, RTS
    outb(base + UART_MCR, 0x03);
    
    // Очистка FIFO
    outb(base + UART_FCR, 0x07);
    
    serial_initialized = true;
}

// Проверка готовности к передаче
bool serial_transmit_ready(void) {
    if (!serial_initialized) return false;
    
    u8 status = inb(serial_base + UART_LSR);
    return (status & UART_LSR_TX_EMPTY) != 0;
}

// Отправка байта
void serial_putchar(char c) {
    if (!serial_initialized) return;
    
    // Ожидание готовности
    while (!serial_transmit_ready()) {
        // Пассивное ожидание
    }
    
    outb(serial_base + UART_TX, (u8)c);
}

// Отправка строки
void serial_print(const char* str) {
    while (*str) {
        serial_putchar(*str);
        str++;
    }
}

// Проверка наличия данных
bool serial_data_ready(void) {
    if (!serial_initialized) return false;
    
    u8 status = inb(serial_base + UART_LSR);
    return (status & UART_LSR_DATA_READY) != 0;
}

// Чтение байта
char serial_getchar(void) {
    if (!serial_initialized) return 0;
    
    // Ожидание данных
    while (!serial_data_ready()) {
        // Пассивное ожидание
    }
    
    return (char)inb(serial_base + UART_RX);
}

// Чтение байта (неблокирующее)
bool serial_read(char* c) {
    if (!serial_initialized || c == NULL) return false;
    
    if (!serial_data_ready()) {
        return false;
    }
    
    *c = (char)inb(serial_base + UART_RX);
    return true;
}

// Отправка байтов
void serial_write(const void* data, size_t size) {
    const char* ptr = (const char*)data;
    for (size_t i = 0; i < size; i++) {
        serial_putchar(ptr[i]);
    }
}

// Очистка буфера приёма
void serial_flush(void) {
    if (!serial_initialized) return;
    
    while (serial_data_ready()) {
        inb(serial_base + UART_RX);
    }
}
