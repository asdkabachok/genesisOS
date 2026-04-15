/*
 * genesisOS - TTY Driver
 * Драйвер терминала
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"


// VGA цвета
#define VGA_COLOR_BLACK         0
#define VGA_COLOR_BLUE          1
#define VGA_COLOR_GREEN         2
#define VGA_COLOR_CYAN          3
#define VGA_COLOR_RED           4
#define VGA_COLOR_MAGENTA       5
#define VGA_COLOR_BROWN         6
#define VGA_COLOR_LIGHT_GREY    7
#define VGA_COLOR_DARK_GREY    8
#define VGA_COLOR_LIGHT_BLUE    9
#define VGA_COLOR_LIGHT_GREEN   10
#define VGA_COLOR_LIGHT_CYAN    11
#define VGA_COLOR_LIGHT_RED     12
#define VGA_COLOR_LIGHT_MAGENTA 13
#define VGA_COLOR_LIGHT_BROWN   14
#define VGA_COLOR_WHITE         15

// VGA буфер
volatile u16* vga_buffer = (volatile u16*)0xB8000;
static u32 terminal_row;
static u32 terminal_column;
static u8 terminal_color;
static u16* terminal_buffer;

static inline u8 vga_entry_color(u8 fg, u8 bg) {
    return fg | (bg << 4);
}

static inline u16 vga_entry(unsigned char uc, u8 color) {
    return (u16)uc | (u16)color << 8;
}

// Инициализация терминала
void tty_init(void) {
    terminal_row = 0;
    terminal_column = 0;
    terminal_color = vga_entry_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
    terminal_buffer = (u16*)vga_buffer;
    
    // Очистка экрана
    for (u32 y = 0; y < 25; y++) {
        for (u32 x = 0; x < 80; x++) {
            terminal_buffer[y * 80 + x] = vga_entry(' ', terminal_color);
        }
    }
}

// Установка цвета
void tty_setcolor(u8 color) {
    terminal_color = color;
}

// Очистка терминала
void tty_clear(void) {
    for (u32 y = 0; y < 25; y++) {
        for (u32 x = 0; x < 80; x++) {
            terminal_buffer[y * 80 + x] = vga_entry(' ', terminal_color);
        }
    }
    terminal_row = 0;
    terminal_column = 0;
}

// Прокрутка экрана
void tty_scroll(void) {
    // Копирование строк вверх
    for (u32 y = 0; y < 24; y++) {
        for (u32 x = 0; x < 80; x++) {
            terminal_buffer[y * 80 + x] = terminal_buffer[(y + 1) * 80 + x];
        }
    }
    
    // Очистка последней строки
    for (u32 x = 0; x < 80; x++) {
        terminal_buffer[24 * 80 + x] = vga_entry(' ', terminal_color);
    }
}

// Вывод символа
void tty_putchar(char c) {
    if (c == '\n') {
        terminal_column = 0;
        terminal_row++;
        if (terminal_row >= 25) {
            terminal_row = 24;
            tty_scroll();
        }
        return;
    }
    
    if (c == '\r') {
        terminal_column = 0;
        return;
    }
    
    if (c == '\t') {
        terminal_column = (terminal_column + 8) & ~7;
        if (terminal_column >= 80) {
            terminal_column = 0;
            terminal_row++;
            if (terminal_row >= 25) {
                terminal_row = 24;
                tty_scroll();
            }
        }
        return;
    }
    
    if (c == '\b') {
        if (terminal_column > 0) {
            terminal_column--;
        }
        terminal_buffer[terminal_row * 80 + terminal_column] = vga_entry(' ', terminal_color);
        return;
    }
    
    terminal_buffer[terminal_row * 80 + terminal_column] = vga_entry(c, terminal_color);
    terminal_column++;
    
    if (terminal_column >= 80) {
        terminal_column = 0;
        terminal_row++;
        if (terminal_row >= 25) {
            terminal_row = 24;
            tty_scroll();
        }
    }
}

// Вывод строки
void tty_write(const char* data, size_t size) {
    for (size_t i = 0; i < size; i++) {
        tty_putchar(data[i]);
    }
}

// Вывод строки (null-terminated)
void tty_print(const char* data) {
    while (*data) {
        tty_putchar(*data);
        data++;
    }
}

// Вывод десятичного числа
void tty_print_dec(u64 value) {
    char buffer[32];
    u32 i = 0;
    
    if (value == 0) {
        tty_print("0");
        return;
    }
    
    while (value > 0) {
        buffer[i++] = '0' + (value % 10);
        value /= 10;
    }
    
    while (i > 0) {
        tty_putchar(buffer[--i]);
    }
}

// Вывод шестнадцатеричного числа
void tty_print_hex(u64 value) {
    char buffer[32];
    u32 i = 0;
    
    tty_print("0x");
    
    if (value == 0) {
        tty_print("0");
        return;
    }
    
    while (value > 0) {
        u8 digit = value & 0xF;
        buffer[i++] = (digit < 10) ? ('0' + digit) : ('A' + digit - 10);
        value >>= 4;
    }
    
    while (i > 0) {
        tty_putchar(buffer[--i]);
    }
}

// Перемещение курсора
void tty_setcursor(u32 row, u32 col) {
    if (row >= 25) row = 24;
    if (col >= 80) col = 79;
    
    terminal_row = row;
    terminal_column = col;
    
    // Программирование контроллера CRT
    u16 pos = row * 80 + col;
    outb(0x3D4, 14);
    outb(0x3D5, (pos >> 8) & 0xFF);
    outb(0x3D4, 15);
    outb(0x3D5, pos & 0xFF);
}
