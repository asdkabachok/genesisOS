/*
 * genesisOS - Mouse Driver
 * Драйвер мыши
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"


// Порт мыши
#define MOUSE_DATA_PORT   0x60
#define MOUSE_CMD_PORT    0x64
#define MOUSE_STATUS_PORT 0x64

// Флаги состояния мыши
#define MOUSE_ENABLED     0x01
#define MOUSE_ACK         0xFA

// Состояние мыши
static bool mouse_enabled = false;
static s32 mouse_x = 0;
static s32 mouse_y = 0;
static u8 mouse_buttons = 0;
static bool mouse_packet_ready = false;

// Очередь событий мыши
#define MOUSE_BUFFER_SIZE 16
typedef struct {
    s32 dx;
    s32 dy;
    u8 buttons;
} mouse_event_t;

static mouse_event_t mouse_buffer[MOUSE_BUFFER_SIZE];
static u32 mouse_head = 0;
static u32 mouse_tail = 0;

// Обработчик прерывания мыши
void mouse_handler(u32 interrupt_num) {
    (void)interrupt_num;
    
    static u8 mouse_cycle = 0;
    static u8 mouse_byte[4];
    
    // Чтение данных от мыши
    u8 data = inb(MOUSE_DATA_PORT);
    
    // Ожидание пакета данных
    if ((data & 0x08) == 0) {
        mouse_cycle = 0;
        return;
    }
    
    mouse_byte[mouse_cycle++] = data;
    
    if (mouse_cycle == 4) {
        mouse_cycle = 0;
        
        // Проверка переполнения
        if ((mouse_byte[0] & 0xC0) != 0) {
            return;
        }
        
        // Извлечение данных
        s32 dx = (s8)(((mouse_byte[0] & 0x10) << 4) | (mouse_byte[1] & 0x0F));
        s32 dy = (s8)(((mouse_byte[0] & 0x20) << 3) | (mouse_byte[2] & 0x0F));
        
        u8 buttons = 0;
        if (mouse_byte[0] & 0x01) buttons |= 1; // Левая кнопка
        if (mouse_byte[0] & 0x02) buttons |= 2; // Правая кнопка
        if (mouse_byte[0] & 0x04) buttons |= 4; // Средняя кнопка
        
        // Инверсия Y (экранные координаты)
        dy = -dy;
        
        // Обновление позиции
        mouse_x += dx;
        mouse_y += dy;
        
        // Ограничение экраном
        if (mouse_x < 0) mouse_x = 0;
        if (mouse_y < 0) mouse_y = 0;
        
        mouse_buttons = buttons;
        
        // Добавление в очередь
        u32 next_head = (mouse_head + 1) % MOUSE_BUFFER_SIZE;
        if (next_head != mouse_tail) {
            mouse_buffer[mouse_head].dx = dx;
            mouse_buffer[mouse_head].dy = dy;
            mouse_buffer[mouse_head].buttons = buttons;
            mouse_head = next_head;
            mouse_packet_ready = true;
        }
    }
    
    // Отправка End Of Interrupt
    if (mouse_cycle == 0) {
        outb(0xA0, 0x20);
    }
    outb(0x20, 0x20);
}

// Инициализация мыши
void mouse_init(void) {
    mouse_x = 320;
    mouse_y = 240;
    mouse_buttons = 0;
    mouse_enabled = false;
    mouse_packet_ready = false;
    mouse_head = 0;
    mouse_tail = 0;
    
    // Включение дополнительного устройства (мыши)
    outb(MOUSE_CMD_PORT, 0xA8);
    
    // Включение прерываний мыши
    outb(MOUSE_CMD_PORT, 0x20);
    u8 status = inb(MOUSE_DATA_PORT);
    status |= 0x02;
    status &= ~0x20;
    outb(MOUSE_CMD_PORT, 0x60);
    outb(MOUSE_DATA_PORT, status);
    
    // Сброс мыши
    outb(MOUSE_CMD_PORT, 0xD4);
    outb(MOUSE_DATA_PORT, 0xFF);
    
    // Ожидание ACK
    u8 ack = 0;
    for (int i = 0; i < 100; i++) {
        ack = inb(MOUSE_DATA_PORT);
        if (ack == MOUSE_ACK) break;
    }
    
    // Установка режима колеса
    outb(MOUSE_CMD_PORT, 0xD4);
    outb(MOUSE_DATA_PORT, 0xF3);
    inb(MOUSE_DATA_PORT);
    
    outb(MOUSE_CMD_PORT, 0xD4);
    outb(MOUSE_DATA_PORT, 0xC8);
    inb(MOUSE_DATA_PORT);
    
    // Включение мыши
    outb(MOUSE_CMD_PORT, 0xD4);
    outb(MOUSE_DATA_PORT, 0xF4);
    inb(MOUSE_DATA_PORT);
    
    mouse_enabled = true;
}

// Получение позиции мыши
void mouse_get_position(s32* x, s32* y) {
    *x = mouse_x;
    *y = mouse_y;
}

// Установка позиции мыши
void mouse_set_position(s32 x, s32 y) {
    mouse_x = x;
    mouse_y = y;
}

// Получение состояния кнопок
u8 mouse_get_buttons(void) {
    return mouse_buttons;
}

// Чтение события мыши
bool mouse_read_event(mouse_event_t* event) {
    if (mouse_head == mouse_tail) {
        return false;
    }
    
    *event = mouse_buffer[mouse_tail];
    mouse_tail = (mouse_tail + 1) % MOUSE_BUFFER_SIZE;
    
    if (mouse_head == mouse_tail) {
        mouse_packet_ready = false;
    }
    
    return true;
}

// Проверка наличия событий
bool mouse_available(void) {
    return mouse_head != mouse_tail;
}
