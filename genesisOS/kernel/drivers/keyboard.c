/*
 * genesisOS - Keyboard Driver
 * Драйвер клавиатуры
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"


// Порт клавиатуры
#define KEYBOARD_DATA_PORT   0x60
#define KEYBOARD_STATUS_PORT 0x64
#define KEYBOARD_CMD_PORT   0x64

// Статус клавиатуры
#define KEYBOARD_OBF         0x01  // Output Buffer Full
#define KEYBOARD_IBF         0x02  // Input Buffer Full
#define KEYBOARD_AUX_DATA    0x20  // Auxiliary data

// Скан-коды
#define KEY_ESCAPE           0x01
#define KEY_1                0x02
#define KEY_2                0x03
#define KEY_3                0x04
#define KEY_4                0x05
#define KEY_5                0x06
#define KEY_6                0x07
#define KEY_7                0x08
#define KEY_8                0x09
#define KEY_9                0x0A
#define KEY_0                0x0B
#define KEY_MINUS            0x0C
#define KEY_EQUAL            0x0D
#define KEY_BACKSPACE        0x0E
#define KEY_TAB              0x0F
#define KEY_Q                0x10
#define KEY_W                0x11
#define KEY_E                0x12
#define KEY_R                0x13
#define KEY_T                0x14
#define KEY_Y                0x15
#define KEY_U                0x16
#define KEY_I                0x17
#define KEY_O                0x18
#define KEY_P                0x19
#define KEY_BRACKET_OPEN     0x1A
#define KEY_BRACKET_CLOSE    0x1B
#define KEY_BACKSLASH        0x1C
#define KEY_CAPSLOCK         0x3A
#define KEY_A                0x1E
#define KEY_S                0x1F
#define KEY_D                0x20
#define KEY_F                0x21
#define KEY_G                0x22
#define KEY_H                0x23
#define KEY_J                0x24
#define KEY_K                0x25
#define KEY_L                0x26
#define KEY_SEMICOLON        0x27
#define KEY_QUOTE            0x28
#define KEY_ENTER            0x1C
#define KEY_LEFT_SHIFT       0x2A
#define KEY_Z                0x2C
#define KEY_X                0x2D
#define KEY_C                0x2E
#define KEY_V                0x2F
#define KEY_B                0x30
#define KEY_N                0x31
#define KEY_M                0x32
#define KEY_COMMA            0x33
#define KEY_PERIOD           0x34
#define KEY_SLASH            0x35
#define KEY_RIGHT_SHIFT      0x36
#define KEY_LEFT_CONTROL     0x1D
#define KEY_LEFT_ALT         0x38
#define KEY_SPACE            0x39

// Состояние клавиш модификаторов
static bool shift_pressed = false;
static bool ctrl_pressed = false;
static bool alt_pressed = false;
static bool caps_lock = false;

// Очередь событий клавиатуры
#define KEYBOARD_BUFFER_SIZE 64
static u8 keyboard_buffer[KEYBOARD_BUFFER_SIZE];
static u32 keyboard_head = 0;
static u32 keyboard_tail = 0;

// Таблица перекодировки скан-кодов в ASCII
static const char scan_to_ascii[] = {
    0, KEY_ESCAPE, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0',
    '-', '=', '\b', '\t', 'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p',
    '[', ']', '\n', 0, 'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';',
    '\'', '`', 0, '\\', 'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/',
    0, '*', 0, ' ', 0
};

static const char scan_to_ascii_shift[] = {
    0, KEY_ESCAPE, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+',
    '\b', '\t', 'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P',
    '{', '}', '\n', 0, 'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':',
    '"', '~', 0, '|', 'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?',
    0, '*', 0, ' ', 0
};

// Обработчик прерывания клавиатуры
void keyboard_handler(u32 interrupt_num) {
    (void)interrupt_num;
    
    // Чтение скан-кода
    u8 scancode = inb(KEYBOARD_DATA_PORT);
    
    // Обработка скан-кода
    bool release = (scancode & 0x80) != 0;
    u8 code = scancode & 0x7F;
    
    // Обработка модификаторов
    switch (code) {
        case KEY_LEFT_SHIFT:
        case KEY_RIGHT_SHIFT:
            shift_pressed = !release;
            break;
            
        case KEY_LEFT_CONTROL:
            ctrl_pressed = !release;
            break;
            
        case KEY_LEFT_ALT:
            alt_pressed = !release;
            break;
            
        case KEY_CAPSLOCK:
            if (!release) {
                caps_lock = !caps_lock;
            }
            break;
    }
    
    // Добавление в буфер (только для нажатий)
    if (!release) {
        // Получение ASCII кода
        const char* table = shift_pressed ? scan_to_ascii_shift : scan_to_ascii;
        char ascii = 0;
        
        if (code < sizeof(scan_to_ascii)) {
            ascii = table[code];
        }
        
        // Добавление в очередь
        u32 next_head = (keyboard_head + 1) % KEYBOARD_BUFFER_SIZE;
        if (next_head != keyboard_tail) {
            keyboard_buffer[keyboard_head] = ascii;
            keyboard_head = next_head;
        }
    }
    
    // Отправка End Of Interrupt
    outb(0x20, 0x20);
}

// Инициализация клавиатуры
void keyboard_init(void) {
    // Очистка буфера
    keyboard_head = 0;
    keyboard_tail = 0;
    
    // Сброс состояния модификаторов
    shift_pressed = false;
    ctrl_pressed = false;
    alt_pressed = false;
    caps_lock = false;
    
    // Включение клавиатуры
    outb(KEYBOARD_CMD_PORT, 0xAE); // Enable keyboard
    outb(KEYBOARD_CMD_PORT, 0x20); // Get current state
    
    u8 status = inb(KEYBOARD_DATA_PORT);
    status |= 0x01; // Enable keyboard interrupt
    status &= ~0x02; // Disable AUX device
    outb(KEYBOARD_CMD_PORT, 0x60); // Set state
    outb(KEYBOARD_DATA_PORT, status);
    
    // Очистка буфера данных
    inb(KEYBOARD_DATA_PORT);
}

// Чтение символа из буфера (неблокирующее)
bool keyboard_read(char* c) {
    if (keyboard_head == keyboard_tail) {
        return false;
    }
    
    *c = keyboard_buffer[keyboard_tail];
    keyboard_tail = (keyboard_tail + 1) % KEYBOARD_BUFFER_SIZE;
    return true;
}

// Чтение символа (блокирующее)
char keyboard_getchar(void) {
    char c;
    while (!keyboard_read(&c)) {
        // Ожидание
    }
    return c;
}

// Проверка нажатия клавиши
bool keyboard_available(void) {
    return keyboard_head != keyboard_tail;
}

// Получение состояния модификаторов
bool keyboard_shift(void) { return shift_pressed; }
bool keyboard_ctrl(void) { return ctrl_pressed; }
bool keyboard_alt(void) { return alt_pressed; }
bool keyboard_capslock(void) { return caps_lock; }
