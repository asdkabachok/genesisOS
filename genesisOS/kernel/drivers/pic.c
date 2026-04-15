/*
 * genesisOS - PIC Driver
 * Драйвер программируемого контроллера прерываний
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"


// Порты PIC
#define PIC1_COMMAND   0x20
#define PIC1_DATA      0x21
#define PIC2_COMMAND   0xA0
#define PIC2_DATA      0xA1

// Команды PIC
#define PIC_EOI        0x20    // End of interrupt

#define ICW1_INIT      0x10    // Initialization
#define ICW1_ICW4      0x01    // ICW4 needed
#define ICW1_SINGLE    0x02    // Single mode

#define ICW4_8086      0x01    // 8086/88 mode
#define ICW4_AUTO      0x02    // Auto EOI
#define ICW4_BUF_SLAVE 0x08    // Buffered mode slave
#define ICW4_BUF_MASTER 0x04   // Buffered mode master
#define ICW4_SFNM      0x10    // Special fully nested mode

// Глобальные переменные
static bool pic_initialized = false;

// Отправка команды PIC
static void pic_send_command(u8 cmd, u8 pic_num) {
    outb(pic_num == 1 ? PIC1_COMMAND : PIC2_COMMAND, cmd);
}

// Отправка данных PIC
static void pic_send_data(u8 data, u8 pic_num) {
    outb(pic_num == 1 ? PIC1_DATA : PIC2_DATA, data);
}

// Чтение данных PIC
static u8 pic_read_data(u8 pic_num) {
    return inb(pic_num == 1 ? PIC1_DATA : PIC2_DATA);
}

// Инициализация PIC
void pic_init(void) {
    // Сохранение маски
    u8 pic1_mask = pic_read_data(1);
    u8 pic2_mask = pic_read_data(2);
    
    // Начало инициализации ICW1
    pic_send_command(ICW1_INIT | ICW1_ICW4, 1);
    pic_send_command(ICW1_INIT | ICW1_ICW4, 2);
    
    // ICW2 - вектор прерываний
    pic_send_data(0x20, 1);  // IRQ0-IRQ7 -> 0x20-0x27
    pic_send_data(0x28, 2);  // IRQ8-IRQ15 -> 0x28-0x2F
    
    // ICW3 - каскадирование
    pic_send_data(0x04, 1);  // PIC1 имеет подчинённый на линии 2
    pic_send_data(0x02, 2);  // PIC2 подключён к линии 2
    
    // ICW4 - режим
    pic_send_data(ICW4_8086, 1);
    pic_send_data(ICW4_8086, 2);
    
    // Восстановление маски
    pic_send_data(pic1_mask, 1);
    pic_send_data(pic2_mask, 2);
    
    pic_initialized = true;
}

// Разрешение прерывания
void pic_enable_irq(u8 irq) {
    if (!pic_initialized) return;
    
    u16 port = (irq < 8) ? PIC1_DATA : PIC2_DATA;
    u8 mask = 1 << (irq & 7);
    
    u8 current = pic_read_data(irq < 8 ? 1 : 2);
    pic_send_data(current & ~mask, irq < 8 ? 1 : 2);
}

// Запрет прерывания
void pic_disable_irq(u8 irq) {
    if (!pic_initialized) return;
    
    u8 mask = 1 << (irq & 7);
    
    u8 current = pic_read_data(irq < 8 ? 1 : 2);
    pic_send_data(current | mask, irq < 8 ? 1 : 2);
}

// Отправка End of Interrupt
void pic_end_of_interrupt(u8 irq) {
    (void)irq;
    
    // Для IRQ0-7 только на master
    if (irq < 8) {
        outb(PIC1_COMMAND, PIC_EOI);
    }
    // Для IRQ8-15 на оба
    else {
        outb(PIC1_COMMAND, PIC_EOI);
        outb(PIC2_COMMAND, PIC_EOI);
    }
}

// Получение текущей маски
u16 pic_get_mask(void) {
    u8 pic1 = pic_read_data(1);
    u8 pic2 = pic_read_data(2);
    return (pic2 << 8) | pic1;
}

// Установка маски
void pic_set_mask(u16 mask) {
    pic_send_data((u8)(mask & 0xFF), 1);
    pic_send_data((u8)((mask >> 8) & 0xFF), 2);
}
