/*
 * genesisOS - PIT Driver
 * Драйвер программируемого таймера
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"


// Forward declaration
extern void scheduler_tick(void);

// Порт PIT
#define PIT_CHANNEL0   0x40
#define PIT_CHANNEL1   0x41
#define PIT_CHANNEL2   0x42
#define PIT_COMMAND    0x43

// Режимы PIT
#define PIT_MODE_0        0x00  // Interrupt on terminal count
#define PIT_MODE_1        0x02  // Hardware re-triggerable one-shot
#define PIT_MODE_2        0x04  // Rate generator
#define PIT_MODE_3        0x06  // Square wave generator
#define PIT_MODE_4        0x08  // Software triggered strobe
#define PIT_MODE_5        0x0A  // Hardware triggered strobe

// Флаги команды PIT
#define PIT_ACCESS_LATCH  0x00
#define PIT_ACCESS_LO     0x10
#define PIT_ACCESS_HI     0x20
#define PIT_ACCESS_BOTH   0x30

#define PIT_BCD           0x01

// Частота PIT
#define PIT_FREQUENCY      1193182

// Глобальные переменные
/* BUG-DUP-08 FIX: ticks теперь экспортируется для kernel.c */
volatile u32 ticks = 0;
static u32 timer_frequency = 100; // По умолчанию 100 Hz
static bool timer_installed = false;

// Обработчик таймера
void timer_handler(u32 interrupt_num) {
    (void)interrupt_num;
    
    ticks++;
    
    // Вызов планировщика
    scheduler_tick();
    
    // Отправка End Of Interrupt
    outb(0x20, 0x20);
}

// Инициализация таймера
void timer_install(void) {
    ticks = 0;
    timer_installed = true;
    
    // Вычисление делителя
    u16 divisor = PIT_FREQUENCY / timer_frequency;
    
    // Отправка команды
    outb(PIT_COMMAND, 0x36); // Канал 0, доступ к обоим байтам, режим 3
    
    // Отправка делителя
    outb(PIT_CHANNEL0, (u8)(divisor & 0xFF));
    outb(PIT_CHANNEL0, (u8)((divisor >> 8) & 0xFF));
}

// Установка частоты таймера
void timer_set_frequency(u32 frequency) {
    if (!timer_installed || frequency == 0) return;
    
    timer_frequency = frequency;
    
    // Вычисление делителя
    u16 divisor = PIT_FREQUENCY / timer_frequency;
    
    // Отправка команды
    outb(PIT_COMMAND, 0x36);
    
    // Отправка делителя
    outb(PIT_CHANNEL0, (u8)(divisor & 0xFF));
    outb(PIT_CHANNEL0, (u8)((divisor >> 8) & 0xFF));
}

// Получение количества тиков
u32 timer_get_ticks(void) {
    return ticks;
}

// Получение времени в секундах
u32 timer_get_seconds(void) {
    return ticks / timer_frequency;
}

// Миллисекунды с момента загрузки
u32 timer_get_uptime(void) {
    return (ticks * 1000) / timer_frequency;
}

// Задержка в миллисекундах
void timer_delay(u32 ms) {
    u32 start = ticks;
    u32 ticks_needed = (ms * timer_frequency) / 1000;

    while ((ticks - start) < ticks_needed) {
        // Пассивное ожидание
    }
}

/* ============================================================
   BUG-DUP-08 FIX: pit_init и delay_ms теперь здесь
   ============================================================ */
void pit_init(u32 hz) {
    timer_frequency = hz;
    ticks = 0;

    // Вычисление делителя
    u16 divisor = PIT_FREQUENCY / hz;

    // Отправка команды: канал 0, оба байта, режим 3 (square wave)
    outb(PIT_COMMAND, 0x36);

    // Отправка делителя
    outb(PIT_CHANNEL0, (u8)(divisor & 0xFF));
    outb(PIT_CHANNEL0, (u8)((divisor >> 8) & 0xFF));

    timer_installed = true;
}

// delay_ms - алиас для timer_delay
void delay_ms(u32 ms) {
    timer_delay(ms);
}
