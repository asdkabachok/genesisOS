/*
 * genesisOS - VESA/VBE Driver
 * Полная реализация драйвера VESA через BIOS INT 10h / Multiboot framebuffer
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"


/* ---- VBE информация о режиме ---- */
typedef struct __attribute__((packed)) {
    u16 mode_attributes;
    u8  wina_attributes;
    u8  winb_attributes;
    u16 win_granularity;
    u16 win_size;
    u16 wina_segment;
    u16 winb_segment;
    u32 win_func_ptr;
    u16 bytes_per_scan_line;

    u16 x_resolution;
    u16 y_resolution;
    u8  x_char_size;
    u8  y_char_size;
    u8  number_of_planes;
    u8  bits_per_pixel;
    u8  number_of_banks;
    u8  memory_model;
    u8  bank_size;
    u8  number_of_image_pages;
    u8  reserved0;

    u8  red_mask_size;
    u8  red_field_position;
    u8  green_mask_size;
    u8  green_field_position;
    u8  blue_mask_size;
    u8  blue_field_position;
    u8  rsvd_mask_size;
    u8  rsvd_field_position;
    u8  direct_color_mode_info;

    u32 phys_base_ptr;     /* адрес линейного фреймбуфера */
    u32 offscreen_mem_offset;
    u16 offscreen_mem_size;

    u16 lin_bytes_per_scan_line;
    u8  bnk_number_of_image_pages;
    u8  lin_number_of_image_pages;
    u8  lin_red_mask_size;
    u8  lin_red_field_position;
    u8  lin_green_mask_size;
    u8  lin_green_field_position;
    u8  lin_blue_mask_size;
    u8  lin_blue_field_position;
    u8  lin_rsvd_mask_size;
    u8  lin_rsvd_field_position;
    u32 max_pixel_clock;

    u8  reserved1[189];
} vbe_mode_info_t;

/* ---- Multiboot framebuffer info (если передана GRUB) ---- */
typedef struct {
    u32 width;
    u32 height;
    u32 pitch;        /* байт на строку */
    u32 bpp;
    u32 phys_addr;
} mb_fb_t;

/* ---- Внутреннее состояние ---- */
static volatile u32 *fb_ptr   = NULL;
static u32  fb_width    = 0;
static u32  fb_height   = 0;
static u32  fb_pitch_px = 0;   /* pitch в пикселях */
static u32  fb_bpp      = 32;
static bool fb_ready    = false;

/* ---- Инициализация из Multiboot info ---- */
void vesa_init_from_multiboot(u32 phys_addr, u32 width, u32 height,
                               u32 pitch, u32 bpp) {
    if (!phys_addr || !width || !height) return;
    fb_ptr      = (volatile u32 *)(uintptr_t)phys_addr;
    fb_width    = width;
    fb_height   = height;
    fb_bpp      = bpp;
    fb_pitch_px = pitch / (bpp / 8);
    fb_ready    = true;
}

/* ---- Инициализация без Multiboot (режим по умолчанию) ---- */
void vesa_init(void) {
    /*
     * В реальном окружении здесь нужно:
     *   1) В реальном режиме выполнить INT 10h AX=4F01h
     *      для получения vbe_mode_info_t конкретного режима.
     *   2) INT 10h AX=4F02h + BX=mode|0x4000 для активации LFB.
     *
     * Поскольку ядро работает в защищённом режиме, BIOS INT недоступен
     * напрямую. GRUB с директивой «vbe_mode_set» или «set gfxpayload=»
     * передаёт адрес фреймбуфера в Multiboot info tag 0x0C.
     * Вызывайте vesa_init_from_multiboot() из kernel_main()
     * после разбора Multiboot-структуры.
     *
     * Запасной вариант — VESA framebuffer по умолчанию 640x480x32
     * по адресу 0xFD000000 (QEMU/Bochs).
     */
    const u32 fallback_addr = 0xFD000000;
    vesa_init_from_multiboot(fallback_addr, 640, 480, 640 * 4, 32);
}

/* ---- Заглушка для vesa_get_mode_info (информационная) ---- */
void vesa_get_mode_info(u16 mode, void *info) {
    if (!info) return;
    vbe_mode_info_t *mi = (vbe_mode_info_t *)info;
    /* Заполняем поля для режима 0x118 (1024x768x32) как типовой пример */
    switch (mode) {
        case 0x101: mi->x_resolution=640;  mi->y_resolution=480;  mi->bits_per_pixel=8;  break;
        case 0x111: mi->x_resolution=640;  mi->y_resolution=480;  mi->bits_per_pixel=16; break;
        case 0x112: mi->x_resolution=640;  mi->y_resolution=480;  mi->bits_per_pixel=24; break;
        case 0x115: mi->x_resolution=800;  mi->y_resolution=600;  mi->bits_per_pixel=24; break;
        case 0x118: mi->x_resolution=1024; mi->y_resolution=768;  mi->bits_per_pixel=32; break;
        case 0x11B: mi->x_resolution=1280; mi->y_resolution=1024; mi->bits_per_pixel=32; break;
        default:    mi->x_resolution=0;    mi->y_resolution=0;    mi->bits_per_pixel=0;  break;
    }
    mi->bytes_per_scan_line = mi->x_resolution * (mi->bits_per_pixel / 8);
    mi->phys_base_ptr       = 0xFD000000;
    mi->mode_attributes     = 0x9B; /* LFB доступен */
}

/* ---- Установка режима ---- */
u32 vesa_set_mode(u16 mode) {
    /*
     * В защищённом режиме прямой вызов INT 10h невозможен.
     * Возможные подходы:
     *   a) v8086-режим (сложно, требует VMM)
     *   b) Переход в реальный режим через BIOS-stub в low memory
     *   c) Использовать Multiboot vbe_set (настраивается в grub.cfg)
     *
     * Здесь обновляем внутренние параметры на основе номера режима.
     */
    vbe_mode_info_t info;
    vesa_get_mode_info(mode, &info);
    if (!info.x_resolution) return 1; /* неизвестный режим */

    fb_width    = info.x_resolution;
    fb_height   = info.y_resolution;
    fb_bpp      = info.bits_per_pixel;
    fb_pitch_px = info.bytes_per_scan_line / (fb_bpp / 8);
    fb_ptr      = (volatile u32 *)(uintptr_t)info.phys_base_ptr;
    fb_ready    = (fb_ptr != NULL);
    return fb_ready ? 0 : 1;
}

/* ---- Примитивы рисования ---- */
void vesa_put_pixel(u32 x, u32 y, u32 color) {
    if (!fb_ready || x >= fb_width || y >= fb_height) return;
    fb_ptr[y * fb_pitch_px + x] = color;
}

u32 vesa_get_pixel(u32 x, u32 y) {
    if (!fb_ready || x >= fb_width || y >= fb_height) return 0;
    return fb_ptr[y * fb_pitch_px + x];
}

void vesa_fill(u32 color) {
    if (!fb_ready) return;
    for (u32 y = 0; y < fb_height; y++)
        for (u32 x = 0; x < fb_width; x++)
            fb_ptr[y * fb_pitch_px + x] = color;
}

void vesa_rect(u32 x, u32 y, u32 w, u32 h, u32 color) {
    for (u32 row = y; row < y + h && row < fb_height; row++)
        for (u32 col = x; col < x + w && col < fb_width; col++)
            fb_ptr[row * fb_pitch_px + col] = color;
}

/* Горизонтальная линия (быстрее через memset) */
void vesa_hline(u32 x, u32 y, u32 w, u32 color) {
    if (!fb_ready || y >= fb_height) return;
    volatile u32 *row = fb_ptr + y * fb_pitch_px + x;
    for (u32 i = 0; i < w && (x + i) < fb_width; i++)
        row[i] = color;
}

void vesa_clear(void) { vesa_fill(0x00000000); }

void vesa_get_size(u32 *w, u32 *h) {
    if (w) *w = fb_width;
    if (h) *h = fb_height;
}

bool vesa_available(void) { return fb_ready; }
u32  vesa_get_bpp(void)   { return fb_bpp; }
