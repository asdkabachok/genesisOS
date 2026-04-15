/*
 * genesisOS v5.0 — Performance monitoring subsystem
 * Минимальная реализация счётчиков производительности на основе RDTSC.
 * Лицензия: MIT
 */

#include <stdint.h>
#include "../include/genesis/genesis.h"

/* ============================================================
   Внутреннее состояние
   ============================================================ */

#define PERF_MAX_COUNTERS 16

typedef struct {
    const char *name;       /* Имя счётчика */
    uint64_t    value;      /* Текущее значение */
    uint64_t    start;      /* Точка старта (TSC) */
    int         running;    /* 1 — счётчик активен */
} perf_counter_t;

static perf_counter_t perf_counters[PERF_MAX_COUNTERS];
static int            perf_initialized = 0;

/* ============================================================
   Вспомогательные функции
   ============================================================ */

static inline uint64_t perf_rdtsc(void) {
    uint32_t lo, hi;
    __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

/* ============================================================
   Публичный API
   ============================================================ */

/* Инициализация подсистемы. Вызывается один раз при старте ядра. */
void perf_init(void) {
    for (int i = 0; i < PERF_MAX_COUNTERS; i++) {
        perf_counters[i].name    = NULL;
        perf_counters[i].value   = 0;
        perf_counters[i].start   = 0;
        perf_counters[i].running = 0;
    }
    perf_initialized = 1;
}

/*
 * Выделить именованный счётчик.
 * Возвращает индекс [0, PERF_MAX_COUNTERS) или -1 при ошибке.
 */
int perf_alloc(const char *name) {
    if (!perf_initialized) return -1;
    for (int i = 0; i < PERF_MAX_COUNTERS; i++) {
        if (perf_counters[i].name == NULL) {
            perf_counters[i].name    = name;
            perf_counters[i].value   = 0;
            perf_counters[i].start   = 0;
            perf_counters[i].running = 0;
            return i;
        }
    }
    return -1; /* Нет свободных слотов */
}

/* Освободить счётчик. */
void perf_free(int id) {
    if (id < 0 || id >= PERF_MAX_COUNTERS) return;
    perf_counters[id].name    = NULL;
    perf_counters[id].value   = 0;
    perf_counters[id].start   = 0;
    perf_counters[id].running = 0;
}

/* Начать отсчёт времени для счётчика id. */
void perf_start(int id) {
    if (id < 0 || id >= PERF_MAX_COUNTERS) return;
    if (!perf_counters[id].name) return;
    perf_counters[id].start   = perf_rdtsc();
    perf_counters[id].running = 1;
}

/* Остановить счётчик и прибавить прошедшие такты к value. */
void perf_stop(int id) {
    if (id < 0 || id >= PERF_MAX_COUNTERS) return;
    if (!perf_counters[id].running) return;
    uint64_t elapsed = perf_rdtsc() - perf_counters[id].start;
    perf_counters[id].value  += elapsed;
    perf_counters[id].running = 0;
}

/* Сбросить счётчик в ноль (не освобождает слот). */
void perf_reset(int id) {
    if (id < 0 || id >= PERF_MAX_COUNTERS) return;
    perf_counters[id].value   = 0;
    perf_counters[id].start   = 0;
    perf_counters[id].running = 0;
}

/* Получить накопленное значение счётчика (в тактах TSC). */
uint64_t perf_read(int id) {
    if (id < 0 || id >= PERF_MAX_COUNTERS) return 0;
    return perf_counters[id].value;
}

/*
 * Вывести краткую статистику по всем активным счётчикам
 * через serial-порт (если доступен) — для отладки.
 */
void perf_dump(void) {
    if (!perf_initialized) return;
    for (int i = 0; i < PERF_MAX_COUNTERS; i++) {
        if (perf_counters[i].name) {
            /* Простейший вывод: только имя доступно без printf.
               Реальный вывод подключается через serial_write / term_print
               в зависимости от стадии загрузки. */
            (void)perf_counters[i].value; /* Используется вызывающим кодом */
        }
    }
}
