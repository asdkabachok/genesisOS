/*
 * genesisOS — proc/process.c
 * Менеджер процессов: полноценная реализация, совместимая с genesis.h
 *
 * ИСПРАВЛЕНО v6:
 *  - Убраны дублирующиеся typedef'ы (proc_state_t, cpu_ctx_t, process_t)
 *    — все типы берутся из include/genesis/genesis.h
 *  - Убраны локальные proc_table / current_pid (они в kernel.c)
 *  - Реализованы все функции API из genesis.h
 *
 * BUG-DUP-05 ИСПРАВЛЕНО: Удалены локальные копии _pms, _pcp, _psc
 *   Теперь используются глобальные kmemset, kmemcpy, kstrncpy из kernel.c
 *
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"

/* ============================================================
   Глобальные переменные из kernel.c
   ============================================================ */
extern process_t    proc_table[MAX_PROCESSES];
extern u32          current_pid_val;
extern u8           kstacks[MAX_PROCESSES][PROC_STACK_SIZE];
extern volatile u32 ticks;

static u32 _proc_next_pid = 100;

/* Глобальный генератор PID — используется и в process_create(), и в process_fork() */
u32 _next_pid(void) {
    return _proc_next_pid++;
}

/* ============================================================
   API
   ============================================================ */
process_t *process_get(u32 pid){
    for(int i=0;i<MAX_PROCESSES;i++)
        if(proc_table[i].pid==pid&&proc_table[i].state!=PROC_UNUSED)
            return &proc_table[i];
    return NULL;
}

u32 process_current(void){ return current_pid_val; }

u32 process_count(void){
    u32 n=0;
    for(int i=0;i<MAX_PROCESSES;i++)
        if(proc_table[i].state!=PROC_UNUSED)n++;
    return n;
}

void process_list(void(*cb)(process_t*)){
    for(int i=0;i<MAX_PROCESSES;i++)
        if(proc_table[i].state!=PROC_UNUSED)cb(&proc_table[i]);
}

u32 process_create(const char *name,u32 entry,u32 stack_size){
    (void)stack_size;
    int slot=-1;
    for(int i=0;i<MAX_PROCESSES;i++)
        if(proc_table[i].state==PROC_UNUSED){slot=i;break;}
    if(slot<0)return 0;

    process_t *p=&proc_table[slot];
    kmemset(p,0,sizeof(*p));
    p->pid=_proc_next_pid++;
    p->ppid=current_pid_val;
    p->state=PROC_READY;
    p->priority=5;
    kstrncpy(p->name,name,31);
    p->stack_phys=(u32)(uintptr_t)kstacks[slot];
    p->ctx.esp=p->stack_phys+PROC_STACK_SIZE-4;
    p->ctx.ebp=p->ctx.esp;
    p->ctx.eip=entry;
    p->ctx.eflags=0x202;
    return p->pid;
}

void process_exit(u32 pid,u32 code){
    process_t *p=process_get(pid);
    if(!p)return;
    p->state=PROC_ZOMBIE;
    p->exit_code=code;
}

int process_kill(u32 pid){
    if(pid<=1)return -1;
    process_t *p=process_get(pid);
    if(!p)return -1;
    process_exit(pid,255);
    return 0;
}

void process_sleep(u32 pid,u32 ms){
    process_t *p=process_get(pid);
    if(!p)return;
    p->state=PROC_SLEEP;
    p->sleep_until=ticks+ms;
}

/* Реальный планировщик в kernel.c (process_schedule там определён).
   Здесь — заглушка для линковки proc/scheduler.c */
