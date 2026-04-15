/*
 * genesisOS - Scheduler
 * Round-Robin + Priority планировщик с поддержкой квантов времени
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"



#define SCHED_TIMESLICE_MS  10   /* квант времени: 10 мс */
#define SCHED_HZ            1000 /* BUG-005: реальная частота PIT = 1000 Гц */
/* Тиков на квант: 10ms / 1ms_per_tick = 10 */
#define SCHED_TICKS_PER_SLICE (SCHED_TIMESLICE_MS * SCHED_HZ / 1000)

typedef enum {
    SCHED_RR       = 0,
    SCHED_PRIORITY = 1
} sched_policy_t;

static sched_policy_t policy       = SCHED_RR;
static u32            sched_ticks  = 0;
static u32            current_slice = 0;
static bool           preempt_pending = false;

/* Внешние функции из process.c */
extern void process_schedule(void);
extern u32  process_current(void);

/* ---- Инициализация ---- */
void scheduler_init(void) {
    policy          = SCHED_RR;
    sched_ticks     = 0;
    current_slice   = 0;
    preempt_pending = false;
}

/* ---- Вызывается из IRQ0 (PIT timer, 100Hz) ---- */
void scheduler_tick(void) {
    sched_ticks++;
    current_slice++;

    if (current_slice >= SCHED_TICKS_PER_SLICE) {
        current_slice   = 0;
        preempt_pending = true;
        /* Вызываем планировщик — переключение контекста */
        process_schedule();
    }
}

/* ---- API ---- */
void scheduler_set_policy(sched_policy_t p) {
    policy        = p;
    current_slice = 0; /* сбросить квант при смене политики */
}

sched_policy_t scheduler_get_policy(void) { return policy; }

void scheduler_info(u32 *total, u32 *slice) {
    if (total) *total = sched_ticks;
    if (slice) *slice = current_slice;
}

bool scheduler_preempt_pending(void) {
    bool r = preempt_pending;
    preempt_pending = false;
    return r;
}

u32 scheduler_uptime_ticks(void) { return sched_ticks; }

/*
 * Время в миллисекундах.
 * BUG-FIX: SCHED_HZ=1000, поэтому 1000/1000=1 (целочисленное деление).
 * Функция возвращает просто sched_ticks (1 тик = 1 мс).
 */
u32 scheduler_uptime_ms(void) { return sched_ticks; }
