/*
 * genesisOS - VGA Driver
 * VGA видео драйвер
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"



// Forward declarations
extern void* memcpy(void* dest, const void* src, size_t n);

static inline s32 abs(s32 x) { return x < 0 ? -x : x; }

// VGA порты
#define VGA_CRTC_INDEX    0x3D4
#define VGA_CRTC_DATA     0x3D5
#define VGA_MISC_READ     0x3CC
#define VGA_MISC_WRITE    0x3C2
#define VGA_INSTAT_READ   0x3DA
#define VGA_FEATURE_READ  0x3DA
#define VGA_ATTR_INDEX    0x3C0
#define VGA_ATTR_WRITE    0x3C0
#define VGA_ATTR_READ     0x3C1
#define VGA_SEQ_INDEX     0x3C4
#define VGA_SEQ_DATA      0x3C5
#define VGA_GRC_INDEX     0x3CE
#define VGA_GRC_DATA      0x3CF

// Режимы VESA
#define VBE_VESA_MODE     0x4F02
#define VBE_GET_MODE_INFO 0x4F01

// Информация о видео режиме VESA
typedef struct {
    u16 mode_attributes;
    u8 win_a_attributes;
    u8 win_b_attributes;
    u16 win_granularity;
    u16 win_size;
    u16 win_a_segment;
    u16 win_b_segment;
    u32 win_func_ptr;
    u16 bytes_per_scanline;
    u16 x_resolution;
    u16 y_resolution;
    u8 x_char_size;
    u8 y_char_size;
    u8 number_of_planes;
    u8 bits_per_pixel;
    u8 number_of_banks;
    u8 memory_model;
    u8 bank_size;
    u8 number_of_image_pages;
    u8 reserved1;
    u8 red_mask_size;
    u8 red_field_position;
    u8 green_mask_size;
    u8 green_field_position;
    u8 blue_mask_size;
    u8 blue_field_position;
    u8 reserved_mask_size;
    u8 reserved_field_position;
    u32 direct_color_mode_info;
    u32 phys_base_ptr;
    u32 reserved2;
    u16 reserved3;
} vesa_mode_info_t;

// Глобальные переменные видео драйвера
static u32 vga_width = 80;
static u32 vga_height = 25;
static u32 vgaPitch = 80 * 2;
static u32 vgaFramebuffer = 0xA0000;
static bool vga_initialized = false;
static bool vesa_available = false;

// Инициализация VGA
void vga_init(void) {
    vga_initialized = true;
    vesa_available = false;
    
    // Установка стандартного текстового режима 80x25
    vga_width = 80;
    vga_height = 25;
    vgaPitch = vga_width * 2;
    vgaFramebuffer = 0xB8000;
}

// FIX: vesa_init / vesa_get_mode_info / vesa_set_mode removed from vga.c
// FIX: they duplicated symbols in vesa.c and used BIOS int 0x10 which is unavailable in long mode.
// FIX: the working implementation lives in drivers/vesa.c.

void vga_fill_rect(u32 x, u32 y, u32 width, u32 height, u32 color) {
    if (!vga_initialized) return;
    
    volatile u8* fb = (volatile u8*)vgaFramebuffer;
    
    for (u32 py = y; py < y + height; py++) {
        for (u32 px = x; px < x + width; px++) {
            u32 offset = py * vgaPitch + px * 2;
            fb[offset] = (u8)(color & 0xFF);
            fb[offset + 1] = (u8)((color >> 8) & 0xFF);
        }
    }
}

// Рисование пикселя
void vga_put_pixel(u32 x, u32 y, u32 color) {
    if (!vga_initialized) return;
    if (x >= vga_width || y >= vga_height) return;
    
    volatile u8* fb = (volatile u8*)vgaFramebuffer;
    u32 offset = y * vgaPitch + x * 2;
    
    fb[offset] = (u8)(color & 0xFF);
    fb[offset + 1] = (u8)((color >> 8) & 0xFF);
}

// Получение пикселя
u32 vga_get_pixel(u32 x, u32 y) {
    if (!vga_initialized) return 0;
    if (x >= vga_width || y >= vga_height) return 0;
    
    volatile u8* fb = (volatile u8*)vgaFramebuffer;
    u32 offset = y * vgaPitch + x * 2;
    
    return fb[offset] | (fb[offset + 1] << 8);
}

// Рисование линии
void vga_draw_line(u32 x1, u32 y1, u32 x2, u32 y2, u32 color) {
    s32 dx = x2 - x1;
    s32 dy = y2 - y1;
    s32 steps;
    
    if (abs(dx) > abs(dy)) {
        steps = abs(dx);
    } else {
        steps = abs(dy);
    }
    
    if (steps == 0) {
        vga_put_pixel(x1, y1, color);
        return;
    }
    
    /* Целочисленная линия Брезенхэма (без float) */
    s32 sx  = dx > 0 ? 1 : -1;
    s32 sy  = dy > 0 ? 1 : -1;
    s32 adx = dx < 0 ? -dx : dx;
    s32 ady = dy < 0 ? -dy : dy;
    s32 err2 = adx - ady;
    s32 cx  = (s32)x1, cy = (s32)y1;
    for (s32 i = 0; i <= steps; i++) {
        vga_put_pixel((u32)cx, (u32)cy, color);
        s32 e2 = 2 * err2;
        if (e2 > -ady) { err2 -= ady; cx += sx; }
        if (e2 <  adx) { err2 += adx; cy += sy; }
    }
}

// Информация о текущем режиме
void vga_get_resolution(u32* width, u32* height) {
    *width = vga_width;
    *height = vga_height;
}

// Ожидание вертикальной синхронизации
void vga_vsync(void) {
    // Ожидание бита VRetrace
    while (1) {
        u8 status;
        __asm__ volatile ("inb %1, %0" : "=a"(status) : "Nd"(0x3DA));
        if ((status & 8) == 0) break;
    }
    while (1) {
        u8 status;
        __asm__ volatile ("inb %1, %0" : "=a"(status) : "Nd"(0x3DA));
        if ((status & 8) != 0) break;
    }
}
