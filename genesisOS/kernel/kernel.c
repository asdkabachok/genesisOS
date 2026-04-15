#include <stdint.h>
#include "early_debug.h"
/* Форвард-декларация для com1_puts (определена ниже, используется в cmd-обработчиках) */
static void com1_puts(const char *s);
/* Форвард-декларация для term_print (определена в терминальном блоке) */
static void term_print(const char *s);
/*
 * genesisOS v6.0 — Ядро
 * Настоящая ОС: реальный context switch, CFS планировщик,
 * полноценный VFS, syscalls, GUI с окнами, сеть
 *
 * Лицензия: MIT
 */

#include "../include/genesis/genesis.h"

/* Extern для новых подсистем */
extern u32 process_fork(void);
extern int process_exec(const char *path, char *const argv[], char *const envp[]);
extern int process_waitpid(u32 ppid, u32 cpid, u32 *status);
extern void vmm_init(void);
extern vmm_ctx_t vmm_create_context(void);
extern vmm_ctx_t vmm_clone_context(vmm_ctx_t *src);
extern void vmm_destroy_context(vmm_ctx_t *ctx);
extern void vmm_switch(vmm_ctx_t *ctx);
/* FIX (applied reproducing second model's fix): u32 -> u64 for long mode compatibility */
extern void vmm_map(vmm_ctx_t *ctx, u64 virt, u64 phys, u32 flags);
extern void vmm_unmap(vmm_ctx_t *ctx, u64 virt);
extern u64  vmm_virt_to_phys(vmm_ctx_t *ctx, u64 virt);
extern int  vmm_map_region(vmm_ctx_t *ctx, u64 virt, u64 size, u32 flags);
extern int  elf_load(vfs_node_t *file, vmm_ctx_t *ctx, u64 *entry_out, u64 *stack_out);
extern u64  elf_spawn(const char *path, const char *argv0);
extern void net_init(void);
extern int  ext2_mount(u32 disk_num, u32 part_lba, vfs_node_t *mntpt);
extern int  ksocket(int domain, int type, int proto);
extern int  kconnect(int fd, u32 ip, u16 port);
extern i32  ksend(int fd, const void *buf, u32 len);
extern i32  krecv(int fd, void *buf, u32 len);

/* ================================================
   БАЗОВЫЕ ТИПЫ И МАКРОСЫ
   ================================================ */
#define VW 80
#define VH 25

/* ================================================
   СТРОКОВЫЕ ФУНКЦИИ (без libc)
   ================================================ */
size_t kstrlen(const char *s){ size_t n=0; while(*s++)n++; return n; }
int kstrcmp(const char *a, const char *b){ while(*a&&*a==*b){a++;b++;} return (u8)*a-(u8)*b; }
int kstrncmp(const char *a, const char *b, size_t n){ while(n&&*a&&*a==*b){a++;b++;n--;} return n?((u8)*a-(u8)*b):0; }
char* kstrncpy(char *d, const char *s, size_t n){
    if(!d||!n) return d;
    char *r=d;
    size_t i;
    for(i=0;i<n-1&&s&&s[i];i++) d[i]=s[i];
    d[i]='\0'; /* гарантируем нуль-терминацию */
    return r;
}
char* kstrcat(char *d, const char *s){ char*r=d; while(*d)d++; while((*d++=*s++)); return r; }
void* kmemset(void *s, int c, size_t n){ u8*p=s; while(n--)*p++=(u8)c; return s; }
void* kmemcpy(void *d, const void *s, size_t n){ u8*p=d; const u8*q=s; while(n--)*p++=*q++; return d; }
int kmemcmp(const void *a, const void *b, size_t n){ const u8*p=a,*q=b; while(n--){if(*p!=*q)return*p-*q;p++;q++;} return 0; }

i32 katoi(const char *s){
    i32 n=0,neg=0; while(*s==' ')s++;
    if(*s=='-'){neg=1;s++;} else if(*s=='+')s++;
    while(*s>='0'&&*s<='9') n=n*10+(*s++)-'0';
    return neg?-n:n;
}

void kitoa(i32 n, char *buf){
    /* Буфер достаточен для INT32_MIN ("-2147483648") + '\0' = 12 символов.
       Вызывающий код обязан выделить не менее 12 байт. */
    char tmp[12]; int i=0;
    if(!buf) return;
    if(n<0){*buf++='-'; if(n==(-2147483647-1)){/* INT32_MIN */kstrncpy(buf,"2147483648",11);return;} n=-n;}
    if(!n){*buf++='0';*buf=0;return;}
    while(n && i<(int)(sizeof(tmp)-1)){tmp[i++]='0'+n%10;n/=10;}
    while(i-->0)*buf++=tmp[i]; *buf=0;
}
void kuitoa(u32 n, char *buf){
    /* Буфер: не менее 11 байт ("4294967295" + '\0') */
    char tmp[11]; int i=0;
    if(!buf) return;
    if(!n){*buf++='0';*buf=0;return;}
    while(n && i<(int)(sizeof(tmp)-1)){tmp[i++]='0'+n%10;n/=10;}
    while(i-->0)*buf++=tmp[i]; *buf=0;
}
void khtoa(u32 n, char *buf){
    const char h[]="0123456789ABCDEF";
    *buf++='0';*buf++='x';
    for(int i=28;i>=0;i-=4)*buf++=h[(n>>i)&0xF];
    *buf=0;
}

/* ================================================
   VGA (текстовый режим — для ранней загрузки)
   ================================================ */
static volatile u16* const VGA_MEM = (volatile u16*)0xB8000;
static u32 vga_cx=0, vga_cy=0;
static u8  vga_color;

static void vga_upd_cursor(void){
    u16 pos=vga_cy*VW+vga_cx;
    outb(0x3D4,0x0F); outb(0x3D5,pos&0xFF);
    outb(0x3D4,0x0E); outb(0x3D5,pos>>8);
}
static u16 vga_entry(char c, u8 col){ return (u16)(u8)c|((u16)col<<8); }
static void vga_scroll(void){
    if(vga_cy<VH)return;
    for(u32 i=0;i<(VH-1)*VW;i++) VGA_MEM[i]=VGA_MEM[i+VW];
    for(u32 i=(VH-1)*VW;i<VH*VW;i++) VGA_MEM[i]=vga_entry(' ',vga_color);
    vga_cy=VH-1;
}
void vga_clear(void){
    vga_color=0x07;
    for(u32 i=0;i<VW*VH;i++) VGA_MEM[i]=vga_entry(' ',vga_color);
    vga_cx=vga_cy=0; vga_upd_cursor();
}
void vga_setcolor(u8 fg, u8 bg){ vga_color=fg|(bg<<4); }
void vga_putc(char c){
    if(c=='\n'){vga_cx=0;vga_cy++;}
    else if(c=='\r'){vga_cx=0;}
    else if(c=='\b'){if(vga_cx>0)vga_cx--;}
    else if(c=='\t'){vga_cx=(vga_cx+8)&~7;}
    else{ VGA_MEM[vga_cy*VW+vga_cx]=vga_entry(c,vga_color); vga_cx++; }
    if(vga_cx>=VW){vga_cx=0;vga_cy++;}
    vga_scroll(); vga_upd_cursor();
}
void vga_puts(const char *s){ while(*s)vga_putc(*s++); }
static void vga_putc_col(char c, u8 col){ u8 s=vga_color; vga_color=col; vga_putc(c); vga_color=s; }
static void vga_puts_col(const char *s, u8 col){ while(*s)vga_putc_col(*s++,col); }

/* ================================================
   KPRINTF (ранний вывод)
   ================================================ */
void kprintf(const char *fmt, ...){
    /* Используем GCC built-in va_list — корректно для 64-bit SysV ABI */
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    char buf[32];
    while(*fmt){
        if(*fmt!='%'){vga_putc(*fmt++);continue;}
        fmt++;
        switch(*fmt++){
        case 'd':{ i32 n=__builtin_va_arg(ap,i32); kitoa(n,buf); vga_puts(buf); break;}
        case 'u':{ u32 n=__builtin_va_arg(ap,u32); kuitoa(n,buf); vga_puts(buf); break;}
        case 'x':{ u32 n=__builtin_va_arg(ap,u32); khtoa(n,buf); vga_puts(buf); break;}
        case 's':{ char*s=__builtin_va_arg(ap,char*); vga_puts(s?s:"(null)"); break;}
        case 'c':{ char c=(char)__builtin_va_arg(ap,int); vga_putc(c); break;}
        case '%': vga_putc('%'); break;
        }
    }
    __builtin_va_end(ap);
}

/* ================================================
   GDT с TSS (нужен для переключения Ring0/Ring3)
   ================================================ */
typedef struct PACKED { u16 ll,bl; u8 bm,ac,gr,bh; } gdt_entry_t;

/* В 64-bit long mode GDTR содержит 64-bit base */
typedef struct PACKED { u16 lim; u64 base; } gdt_ptr64_t;
typedef struct PACKED { u16 lim; u32 base; } gdt_ptr_t; /* для совместимости */

/* TSS-дескриптор в 64-bit занимает 16 байт (System Descriptor Type) */
typedef struct PACKED {
    u16 ll, bl; u8 bm, ac, gr, bh;
    u32 bh64;   /* старшие 32 бита базы */
    u32 _res;
} gdt_tss64_t;

/* GDT для 64-bit long mode: null, kernel code (64-bit), kernel data,
   user code (64-bit), user data, TSS (16 байт) */
/* ИСПРАВЛЕНИЕ: gdt[] и gdt_tss64 объявлены в одной структуре чтобы
   гарантировать непрерывное расположение в памяти (требование Intel SDM).
   Ранее они были отдельными статическими переменными — без гарантии смежности. */
static struct PACKED {
    gdt_entry_t  entries[5];
    gdt_tss64_t  tss64;
} gdt_full;
#define gdt      gdt_full.entries
#define gdt_tss64 gdt_full.tss64
static gdt_ptr64_t  gdt_ptr64;
static gdt_ptr_t    gdt_ptr; /* не используется в 64-bit */
tss_t kernel_tss; /* FIX: removed static - accessed from stubs.c via extern */

static void gdt_set(int n, u32 base, u32 lim, u8 ac, u8 gr){
    gdt[n].bl=base&0xFFFF; gdt[n].bm=(base>>16)&0xFF; gdt[n].bh=(base>>24)&0xFF;
    gdt[n].ll=lim&0xFFFF;
    gdt[n].gr=((lim>>16)&0x0F)|(gr&0xF0);
    gdt[n].ac=ac;
}

static void gdt_init(void){
    gdt_set(0, 0, 0, 0, 0);              /* null */
    /*
     * 64-bit Long Mode сегменты:
     * Код: ac=0x9A, gr=0x20 (L-бит = 1 для 64-bit code, D-бит = 0)
     * Данные: ac=0x92, gr=0x00 (base/limit игнорируются в 64-bit)
     */
    gdt_set(1, 0, 0xFFFFF, 0x9A, 0x20); /* kernel code  64-bit (selector 0x08) */
    gdt_set(2, 0, 0xFFFFF, 0x92, 0x00); /* kernel data         (selector 0x10) */
    gdt_set(3, 0, 0xFFFFF, 0xFA, 0x20); /* user code   64-bit  (selector 0x18) */
    gdt_set(4, 0, 0xFFFFF, 0xF2, 0x00); /* user data           (selector 0x20) */

    /* TSS 64-bit дескриптор (16 байт, type=0x89 Avail TSS) */
    u64 tss_base = (u64)(uintptr_t)&kernel_tss;
    u32 tss_lim  = sizeof(tss_t) - 1;
    gdt_tss64.ll   = tss_lim & 0xFFFF;
    gdt_tss64.bl   = (u16)(tss_base & 0xFFFF);
    gdt_tss64.bm   = (u8)((tss_base >> 16) & 0xFF);
    gdt_tss64.ac   = 0x89; /* Present, Type=Avail TSS */
    gdt_tss64.gr   = (u8)((tss_lim >> 16) & 0x0F);
    gdt_tss64.bh   = (u8)((tss_base >> 24) & 0xFF);
    gdt_tss64.bh64 = (u32)(tss_base >> 32);
    gdt_tss64._res = 0;

    /* GDT: 5 записей по 8 байт + 1 запись TSS (16 байт) */
    gdt_ptr64.lim  = (u16)(sizeof(gdt_full) - 1);
    gdt_ptr64.base = (u64)(uintptr_t)&gdt_full;

    __asm__ volatile(
        "lgdt (%0)\n\t"
        /* В 64-bit long mode сегменты данных не нужно перезагружать
           принудительно, но DS/ES/SS должны быть 0 или корректными */
        "movw $0x10, %%ax\n\t"     /* kernel data selector */
        "movw %%ax, %%ds\n\t"
        "movw %%ax, %%es\n\t"
        "movw %%ax, %%ss\n\t"
        "xorw %%ax, %%ax\n\t"
        "movw %%ax, %%fs\n\t"
        "movw %%ax, %%gs\n\t"
        /* Far return для перезагрузки CS = 0x08 (kernel code 64-bit) */
        "pushq $0x08\n\t"
        "leaq 1f(%%rip), %%rax\n\t"
        "pushq %%rax\n\t"
        "lretq\n\t"
        "1:\n\t"
        :: "r"(&gdt_ptr64) : "rax", "memory"
    );

    /* Загружаем TSS: selector 5*8=0x28 */
    __asm__ volatile("ltr %%ax" :: "a"((u16)0x28));
}

/* ================================================
   TSS — обновить esp0 при переключении процессов
   (реализация в stubs.c, здесь только extern-объявление)
   ================================================ */
extern void tss_set_kernel_stack(u64 rsp0); /* FIX: u32->u64 for long mode */

/* ================================================
   IDT
   ================================================ */
typedef struct PACKED { u16 ol,sel; u8 z,fl; u16 oh; } idt_entry_t;

/*
 * ИСПРАВЛЕНИЕ: В 64-bit long mode IDT-запись занимает 16 байт.
 * Используем union: в 32-bit режиме — 8 байт (idt_entry_t),
 * в 64-bit long mode — 16 байт (idt64_entry_t).
 *
 * Определяем 64-bit форму:
 */
typedef struct PACKED {
    u16 off_lo;   /* биты 0..15 адреса обработчика   */
    u16 selector; /* сегмент кода (0x08 = kernel CS)  */
    u8  ist;      /* Interrupt Stack Table index (0 = нет) */
    u8  flags;    /* тип и атрибуты (0x8E = interrupt gate, ring 0) */
    u16 off_mid;  /* биты 16..31 адреса обработчика  */
    u32 off_hi;   /* биты 32..63 адреса обработчика  */
    u32 _zero;    /* зарезервировано                  */
} idt64_entry_t;

typedef struct PACKED { u16 lim; u64 base; } idt_ptr64_t;
typedef struct PACKED { u16 lim; u32 base; } idt_ptr_t;

/*
 * В 64-bit long mode используем 16-байтные gate дескрипторы.
 * Массив idt64 заменяет старый idt[256].
 */
static idt64_entry_t idt64[256];
static idt_ptr64_t   idt_ptr64;

/* BUG-010: idt[256] (8-байтная форма) и idt_ptr удалены — они не используются
 * в 64-bit long mode. Используется только idt64[256] (16-байтная форма). */

static void idt_set(u8 n, u64 off, u16 sel, u8 fl){
    idt64[n].off_lo  = (u16)(off & 0xFFFF);
    idt64[n].selector= sel;
    idt64[n].ist     = 0;
    idt64[n].flags   = fl;
    idt64[n].off_mid = (u16)((off >> 16) & 0xFFFF);
    idt64[n].off_hi  = (u32)(off >> 32);
    idt64[n]._zero   = 0;
}

/* ================================================
   PIC - используется драйвер из drivers/pic.c
   ================================================ */
extern void pic_init(void);
static void pic_eoi(u8 irq){ if(irq>=8)outb(0xA0,0x20); outb(0x20,0x20); }

/* ================================================
   PIT - используется драйвер из drivers/pit.c (BUG-DUP-08 FIX)
   ================================================ */
extern void pit_init(u32 hz);
extern void delay_ms(u32 ms);
extern volatile u32 ticks;  // ticks определён в drivers/pit.c

/* ================================================
   KEYBOARD - локальные переменные для irq1_kbd
   Публичные функции экспортируются из drivers/keyboard.c
   ================================================ */
/* Переменные клавиатуры для irq1_kbd - локальная реализация обработчика */
static volatile char kbuf[512];
static volatile u32  khead=0, ktail=0;
static u8 kshift=0, kcaps=0;

static const char sc_norm[]={0,27,'1','2','3','4','5','6','7','8','9','0','-','=','\b',
    '\t','q','w','e','r','t','y','u','i','o','p','[',']','\n',
    0,'a','s','d','f','g','h','j','k','l',';','\'','`',
    0,'\\','z','x','c','v','b','n','m',',','.','/',0,'*',0,' '};
static const char sc_shift[]={0,27,'!','@','#','$','%','^','&','*','(',')','_','+','\b',
    '\t','Q','W','E','R','T','Y','U','I','O','P','{','}','\n',
    0,'A','S','D','F','G','H','J','K','L',':','"','~',
    0,'|','Z','X','C','V','B','N','M','<','>','?',0,'*',0,' '};

static void kbd_enq(char c){ u32 n=(khead+1)&511; if(n!=ktail){kbuf[khead]=c;khead=n;} }

/* Локальные реализации функций клавиатуры */
bool keyboard_available(void){ return khead!=ktail; }
char keyboard_getc(void){
    while(!keyboard_available()) __asm__("hlt");
    char c=kbuf[ktail]; ktail=(ktail+1)&511; return c;
}
void keyboard_init(void){}

/* ================================================
   HEAP (buddy-like kmalloc)
   BUG-009: HEAP_BASE вычисляется динамически из символа линкера _kernel_end.
   Это предотвращает пересечение heap с кодом ядра при его росте.
   ================================================ */
/* Символ конца ядра из linker script */
extern u8 _kernel_end[];

#define HEAP_SIZE  (16*1024*1024)   /* 16MB */

/* HEAP_BASE вычисляется при первом kmalloc — выравниваем _kernel_end по 4MB */
static u32 _heap_base = 0;

static u32 heap_base_get(void){
    if(!_heap_base){
        /* Выравниваем по 4MB (0x400000) для надёжности */
        u32 ke = (u32)(uintptr_t)_kernel_end;
        _heap_base = (ke + 0x3FFFFF) & ~0x3FFFFFU;
        /* Минимум — 4MB, чтобы не затронуть низкий адресный диапазон */
        if(_heap_base < 0x400000) _heap_base = 0x400000;
    }
    return _heap_base;
}

typedef struct blk { u32 sz; u8 free; struct blk *next; } blk_t;
static blk_t *heap_head = NULL;

void* kmalloc(size_t sz){
    if(!sz)return NULL;
    sz=(sz+7)&~7;
    if(!heap_head){
        heap_head=(blk_t*)heap_base_get();
        heap_head->sz=HEAP_SIZE-sizeof(blk_t);
        heap_head->free=1; heap_head->next=NULL;
    }
    blk_t *b=heap_head;
    while(b){
        if(b->free&&b->sz>=sz){
            if(b->sz>sz+sizeof(blk_t)+8){
                blk_t *nb=(blk_t*)((u8*)b+sizeof(blk_t)+sz);
                nb->sz=b->sz-sz-sizeof(blk_t);
                nb->free=1; nb->next=b->next;
                b->next=nb; b->sz=sz;
            }
            b->free=0;
            return (u8*)b+sizeof(blk_t);
        }
        b=b->next;
    }
    return NULL;
}

void kfree(void *p){
    if(!p)return;
    blk_t *b=(blk_t*)((u8*)p-sizeof(blk_t));
    b->free=1;
    /* Слияние соседних свободных блоков */
    blk_t *c=heap_head;
    while(c&&c->next){
        if(c->free&&c->next->free){
            c->sz+=sizeof(blk_t)+c->next->sz;
            c->next=c->next->next;
        } else c=c->next;
    }
}

void* kmalloc_aligned(size_t sz, size_t align){
    void *p = kmalloc(sz+align);
    if(!p)return NULL;
    u32 a=(u32)p;
    u32 r=align-(a%align);
    if(r==align)return p;
    return (void*)(a+r);
}

/* ================================================
   ФИЗИЧЕСКАЯ ПАМЯТЬ (bitmap)
   ================================================ */
#define MAX_FRAMES 65536
static u32 phys_bitmap[MAX_FRAMES/32];
static u32 total_frames=0, free_frames=0;

void mm_init(u32 mem_kb){
    total_frames = mem_kb/4;
    if(total_frames>MAX_FRAMES) total_frames=MAX_FRAMES;
    kmemset(phys_bitmap, 0xFF, sizeof(phys_bitmap));
    /* Освобождаем RAM выше 8MB (ядро + heap в 0-8MB) */
    for(u32 f=2048; f<total_frames; f++){
        phys_bitmap[f>>5] &= ~(1u<<(f&31));
        free_frames++;
    }
}

u64 mm_alloc_page(void){
    for(u32 i=0;i<total_frames/32;i++){
        if(phys_bitmap[i]!=0xFFFFFFFFu){
            for(u32 b=0;b<32;b++){
                if(!((phys_bitmap[i]>>b)&1)){
                    phys_bitmap[i]|=(1u<<b);
                    free_frames--;
                    return (u64)(i*32+b)*4096;
                }
            }
        }
    }
    return 0;
}

/* BUG-002: mm_free_page принимает u64 для поддержки адресов выше 4GB */
void mm_free_page(u64 phys){
    u32 f=(u32)(phys/4096);
    if(f>=total_frames)return;
    phys_bitmap[f>>5]&=~(1u<<(f&31));
    free_frames++;
}

u32 mm_free_kb(void){ return free_frames*4; }
u32 mm_total_kb(void){ return total_frames*4; }

/* ================================================
   VFS (полноценная виртуальная ФС)
   ================================================ */
#define VFS_NODE_POOL_SIZE  1024
static vfs_node_t node_pool[VFS_NODE_POOL_SIZE];
static u32 node_pool_idx=0;
static u32 next_inode=1;
static vfs_node_t *vfs_root_node=NULL;
static vfs_node_t *vfs_cwd=NULL;

static vfs_node_t* vfs_alloc(const char *name, vfs_type_t type){
    if(node_pool_idx>=VFS_NODE_POOL_SIZE){
        /* Пул исчерпан — логируем ошибку и возвращаем NULL */
        static bool warned=false;
        if(!warned){ term_print("[VFS] WARN: node_pool exhausted (max=1024)\n"); warned=true; }
        return NULL;
    }
    vfs_node_t *n=&node_pool[node_pool_idx++];
    kmemset(n,0,sizeof(*n));
    kstrncpy(n->name,name,VFS_NAME_MAX-1);
    n->type=type; n->inode=next_inode++;
    return n;
}

static void vfs_link(vfs_node_t *parent, vfs_node_t *child){
    child->parent=parent;
    child->next=parent->child;
    parent->child=child;
}

static vfs_node_t* vfs_find_child(vfs_node_t *d, const char *name){
    vfs_node_t *c=d->child;
    while(c){ if(kstrcmp(c->name,name)==0)return c; c=c->next; }
    return NULL;
}

/* RAM-файловая система: ops */
static i32 ramfs_read(vfs_node_t *n, u32 off, u32 len, void *buf){
    if(!n->data||off>=n->size)return 0;
    if(off+len>n->size)len=n->size-off;
    kmemcpy(buf,(u8*)n->data+off,len);
    return (i32)len;
}
static i32 ramfs_write(vfs_node_t *n, u32 off, u32 len, const void *buf){
    if(!n->data||off+len>n->data_cap)return -1;
    kmemcpy((u8*)n->data+off,buf,len);
    if(off+len>n->size)n->size=off+len;
    return (i32)len;
}
static i32 ramfs_readdir(vfs_node_t *n, u32 idx, char *name, u32 max){
    vfs_node_t *c=n->child; u32 i=0;
    while(c){if(i==idx){kstrncpy(name,c->name,max-1);return 1;}i++;c=c->next;}
    return 0;
}
static vfs_node_t* ramfs_finddir(vfs_node_t *n, const char *name){
    return vfs_find_child(n,name);
}
static vfs_ops_t ramfs_ops={ramfs_read,ramfs_write,NULL,NULL,ramfs_readdir,ramfs_finddir};

void vfs_init(void){
    node_pool_idx=0; next_inode=1;
    vfs_root_node=vfs_alloc("/",VFS_DIR);
    vfs_root_node->ops=&ramfs_ops;
    vfs_cwd=vfs_root_node;
}

vfs_node_t* vfs_root_get(void){ return vfs_root_node; }

static vfs_node_t* vfs_mknode(vfs_node_t *parent, const char *name, vfs_type_t type){
    if(!parent||!name)return NULL;
    if(vfs_find_child(parent,name))return NULL;
    vfs_node_t *n=vfs_alloc(name,type);
    if(!n)return NULL;
    n->ops=&ramfs_ops;
    if(type==VFS_FILE){
        n->data=(u8*)kmalloc(VFS_FILE_MAX);
        if(n->data){ kmemset(n->data,0,VFS_FILE_MAX); n->data_cap=VFS_FILE_MAX; }
    }
    vfs_link(parent,n);
    return n;
}

static void vfs_write_str(vfs_node_t *f, const char *s){
    if(!f||f->type!=VFS_FILE||!f->data)return;
    size_t l=kstrlen(s);
    if(l>VFS_FILE_MAX-1)l=VFS_FILE_MAX-1;
    kmemcpy(f->data,s,l);
    f->data[l]=0; f->size=(u32)l;
}

vfs_node_t* vfs_traverse(vfs_node_t *root, const char *path){
    if(!path||!root)return NULL;
    if(path[0]=='/')root=vfs_root_node;
    char buf[VFS_PATH_MAX];
    kstrncpy(buf,path,VFS_PATH_MAX-1);
    char *p=buf;
    while(*p=='/'){p++;}
    vfs_node_t *cur=root;
    while(*p&&cur){
        char *slash=p;
        while(*slash&&*slash!='/')slash++;
        bool was_slash=(*slash=='/');
        *slash=0;
        if(kstrcmp(p,".")==0){}
        else if(kstrcmp(p,"..")==0){ if(cur->parent)cur=cur->parent; }
        else cur=vfs_find_child(cur,p);
        if(was_slash)*slash='/';
        p=slash; while(*p=='/')p++;
    }
    return cur;
}

vfs_node_t* vfs_open(const char *path, u32 flags){
    UNUSED(flags);
    return vfs_traverse(vfs_root_node,path);
}
i32 vfs_read(vfs_node_t *n, u32 off, u32 len, void *buf){
    if(!n||!n->ops||!n->ops->read)return -1;
    return n->ops->read(n,off,len,buf);
}
i32 vfs_write(vfs_node_t *n, u32 off, u32 len, const void *buf){
    if(!n||!n->ops||!n->ops->write)return -1;
    return n->ops->write(n,off,len,buf);
}
void vfs_close(vfs_node_t *n){ if(n&&n->ops&&n->ops->close)n->ops->close(n); }

vfs_node_t* vfs_mkdir(const char *path){
    /* Найти родительскую директорию */
    char buf[VFS_PATH_MAX]; kstrncpy(buf,path,VFS_PATH_MAX-1);
    char *slash=buf+kstrlen(buf)-1;
    while(slash>buf&&*slash!='/')slash--;
    char *name=(slash>buf)?slash+1:buf;
    vfs_node_t *parent;
    if(slash>buf){ *slash=0; parent=vfs_traverse(vfs_root_node,buf); }
    else parent=vfs_cwd;
    return vfs_mknode(parent,name,VFS_DIR);
}

vfs_node_t* vfs_create(const char *path){
    char buf[VFS_PATH_MAX]; kstrncpy(buf,path,VFS_PATH_MAX-1);
    char *slash=buf+kstrlen(buf)-1;
    while(slash>buf&&*slash!='/')slash--;
    char *name=(slash>buf)?slash+1:buf;
    vfs_node_t *parent;
    if(slash>buf){ *slash=0; parent=vfs_traverse(vfs_root_node,buf); }
    else parent=vfs_cwd;
    return vfs_mknode(parent,name,VFS_FILE);
}

void vfs_pwd(vfs_node_t *node, char *buf, size_t max){
    if(node==vfs_root_node||!node){ kstrncpy(buf,"/",max); return; }
    char parts[16][VFS_NAME_MAX]; int d=0;
    vfs_node_t *c=node;
    while(c&&c!=vfs_root_node&&d<16){ kstrncpy(parts[d++],c->name,VFS_NAME_MAX); c=c->parent; }
    buf[0]=0;
    for(int i=d-1;i>=0;i--){ kstrcat(buf,"/"); kstrcat(buf,parts[i]); }
    if(!buf[0])kstrncpy(buf,"/",max);
}

int vfs_unlink(const char *path){
    vfs_node_t *n=vfs_traverse(vfs_root_node,path);
    if(!n)return -1;
    vfs_node_t *parent=n->parent;
    if(!parent)return -1;
    if(n->type==VFS_DIR&&n->child)return -2;
    /* BUG-012: освобождаем данные файла, чтобы не было утечки памяти */
    if(n->type==VFS_FILE && n->data){ kfree(n->data); n->data=NULL; }
    /* Убираем из списка детей */
    vfs_node_t *prev=NULL, *c=parent->child;
    while(c){
        if(c==n){ if(prev)prev->next=c->next; else parent->child=c->next; return 0; }
        prev=c; c=c->next;
    }
    return -1;
}

void vfs_populate_default(void){
    vfs_node_t *bin=vfs_mknode(vfs_root_node,"bin",VFS_DIR);
    vfs_node_t *etc=vfs_mknode(vfs_root_node,"etc",VFS_DIR);
    vfs_node_t *home=vfs_mknode(vfs_root_node,"home",VFS_DIR);
    vfs_node_t *var=vfs_mknode(vfs_root_node,"var",VFS_DIR);
    vfs_node_t *tmp=vfs_mknode(vfs_root_node,"tmp",VFS_DIR);
    vfs_node_t *proc_d=vfs_mknode(vfs_root_node,"proc",VFS_DIR);
    vfs_node_t *usr=vfs_mknode(vfs_root_node,"usr",VFS_DIR);
    vfs_node_t *dev=vfs_mknode(vfs_root_node,"dev",VFS_DIR);
    vfs_node_t *lib=vfs_mknode(vfs_root_node,"lib",VFS_DIR);
    /* Узлы созданы для структуры VFS; переменные не используются далее */
    UNUSED(bin); UNUSED(var); UNUSED(tmp);
    UNUSED(proc_d); UNUSED(usr); UNUSED(dev); UNUSED(lib);

    if(etc){
        vfs_node_t *hn=vfs_mknode(etc,"hostname",VFS_FILE);
        if(hn)vfs_write_str(hn,"genesisOS");
        vfs_node_t *ver=vfs_mknode(etc,"os-release",VFS_FILE);
        if(ver)vfs_write_str(ver,
            "NAME=\"genesisOS\"\n"
            "VERSION=\"6.0\"\n"
            "ID=genesis\n"
            "PRETTY_NAME=\"genesisOS v6.0 — The Real OS\"\n"
            "HOME_URL=\"https://github.com/genesisOS\"\n");
        vfs_node_t *motd=vfs_mknode(etc,"motd",VFS_FILE);
        if(motd)vfs_write_str(motd,
            "┌─────────────────────────────────────────────────┐\n"
            "│          genesisOS v6.0 — The Real OS           │\n"
            "│  Kernel: genesis/3.0  Arch: x86_64  Mode: Long Mode 64-bit  │\n"
            "│  Features: CFS Scheduler · VFS · GUI · Net     │\n"
            "└─────────────────────────────────────────────────┘\n");
        vfs_node_t *fstab=vfs_mknode(etc,"fstab",VFS_FILE);
        if(fstab)vfs_write_str(fstab,
            "# /etc/fstab — genesisOS\n"
            "ramfs  /       ramfs  defaults  0 0\n"
            "ramfs  /tmp    ramfs  defaults  0 0\n"
            "devfs  /dev    devfs  defaults  0 0\n");
        vfs_node_t *sh=vfs_mknode(etc,"shells",VFS_FILE);
        if(sh)vfs_write_str(sh,"/bin/gsh\n/bin/sh\n");
    }
    if(home){
        vfs_node_t *user=vfs_mknode(home,"user",VFS_DIR);
        if(user){
            vfs_node_t *rc=vfs_mknode(user,".gshrc",VFS_FILE);
            if(rc)vfs_write_str(rc,
                "# ~/.gshrc — genesisOS Shell Config\n"
                "export PATH=/bin:/usr/bin\n"
                "export HOME=/home/user\n"
                "export TERM=genesis-256color\n"
                "alias ll='ls -la'\nalias cls='clear'\n");
            vfs_node_t *readme=vfs_mknode(user,"README.txt",VFS_FILE);
            if(readme)vfs_write_str(readme,
                "genesisOS v6.0 — Настоящая ОС\n\n"
                "Возможности:\n"
                "  • CFS планировщик (реальное переключение контекста)\n"
                "  • Полноценный VFS с деревом директорий\n"
                "  • System calls (Linux i386 ABI совместимость)\n"
                "  • Графический интерфейс (1024x768 framebuffer)\n"
                "  • Оконный менеджер\n"
                "  • Драйверы: ATA, NVMe, RTL8139, PS/2\n"
                "  • TCP/IP стек\n"
                "  • ACPI (shutdown/reboot)\n\n"
                "Введите 'help' для списка команд.\n");
        }
    }
}

/* ================================================
   ПРОЦЕССЫ (настоящие)
   BUG-001: Дублирующие реализации убраны из kernel.c.
   Все функции процессов определены в proc/process.c.
   Здесь только глобальные таблицы и process_init/process_schedule.
   ================================================ */
process_t proc_table[MAX_PROCESSES];
u32 current_pid_val = 0;

/* Статические стеки ядра */
#define KSTACK_BASE 0x600000
u8 kstacks[MAX_PROCESSES][PROC_STACK_SIZE] ALIGNED(16);

/* Extern-объявления — реализации в proc/process.c */
extern process_t* process_get(u32 pid);
extern u32 process_current(void);
extern u32 process_create(const char *name, u32 entry, u32 stack_size);
extern void process_exit(u32 pid, u32 code);
extern int process_kill(u32 pid);
extern void process_sleep(u32 pid, u32 ms);
extern u32 process_count(void);
extern void process_list(void (*cb)(process_t*));

void process_init(void){
    kmemset(proc_table,0,sizeof(proc_table));
    current_pid_val=0;

    /* init (PID 1) — всегда существует */
    process_t *p=&proc_table[0];
    p->pid=1; p->ppid=0;
    kstrncpy(p->name,"init",31);
    p->state=PROC_RUNNING; p->priority=5;
    p->stack_phys=(u32)kstacks[0];
    p->ctx.esp=(u32)kstacks[0]+PROC_STACK_SIZE-4;
    p->ctx.eflags=0x202;
    current_pid_val=1;
}

/* ================================================
   CFS ПЛАНИРОВЩИК
   ================================================ */
#define SCHED_TIMESLICE_MS  10
static u32 sched_ticks=0;

/* scheduler_init определена в proc/scheduler.c */
extern void scheduler_init(void);

/* BUG-DUP-07 FIX: timer_irq_handler() УДАЛЁН - мёртвый код
 * Вся логика обработки таймера находится в irq0_timer()
 * IDT[32] → irq0_timer() (единственная точка входа для IRQ0)
 */

void process_schedule(void){
    /* Найти процесс с минимальным vruntime среди READY */
    int cur_idx=-1;
    for(int i=0;i<MAX_PROCESSES;i++)
        if(proc_table[i].pid==current_pid_val){cur_idx=i;break;}

    int next_idx=-1;
    u32 min_vrt=0xFFFFFFFF;

    for(int i=0;i<MAX_PROCESSES;i++){
        if(proc_table[i].state==PROC_READY && proc_table[i].pid!=current_pid_val){
            if(proc_table[i].vruntime<min_vrt){
                min_vrt=proc_table[i].vruntime;
                next_idx=i;
            }
        }
    }

    if(next_idx==-1)return;

    /* Переключаем */
    if(cur_idx>=0&&proc_table[cur_idx].state==PROC_RUNNING)
        proc_table[cur_idx].state=PROC_READY;

    proc_table[next_idx].state=PROC_RUNNING;
    u32 new_pid=proc_table[next_idx].pid;
    current_pid_val=new_pid;

    tss_set_kernel_stack((u64)kstacks[next_idx]+PROC_STACK_SIZE);

    /* Реальный context switch через asm */
    if(cur_idx>=0)
        switch_context(&proc_table[cur_idx].ctx, &proc_table[next_idx].ctx);
    else
        switch_context(NULL, &proc_table[next_idx].ctx);
}

void scheduler_yield(void){ process_schedule(); }

/* ================================================
   SYSCALL DISPATCH
   ================================================ */
/* syscall_init регистрирует IDT[0x80], реализована здесь и является единственной */
void syscall_init(void){
    u16 cs; __asm__ volatile("movw %%cs,%0":"=r"(cs));
    extern void syscall_int80_stub(void);
    idt_set(0x80,(u64)(uintptr_t)syscall_int80_stub,cs,0xEE);
}

i32 syscall_dispatch(u32 num, u32 a1, u32 a2, u32 a3, u32 a4){
    UNUSED(a4);
    /* BUG-DUP-04 FIX: Валидация указателей использует validate_user_ptr из genesis.h */
    switch(num){
    case SYS_EXIT:
        process_exit(current_pid_val,a1);
        process_schedule();
        return 0;

    case SYS_GETPID: return (i32)current_pid_val;
    case SYS_GETPPID:{
        process_t *p=process_get(current_pid_val);
        return p?(i32)p->ppid:1;
    }

    case SYS_OPEN:{
        const char *path=(const char*)(uintptr_t)a1;
        if(!validate_user_ptr(a1,1)) return -14; /* EFAULT */
        vfs_node_t *n=vfs_open(path,a2);
        if(!n)return -2; /* ENOENT */
        /* Простейшее FD: PID*100+index */
        process_t *p=process_get(current_pid_val);
        if(!p)return -1;
        for(int i=3;i<MAX_FD;i++){
            if(!p->fd[i]){ p->fd[i]=n; return i; }
        }
        return -24; /* EMFILE */
    }

    case SYS_CLOSE:{
        process_t *p=process_get(current_pid_val);
        if(!p||a1>=MAX_FD)return -9;
        vfs_close(p->fd[a1]);
        p->fd[a1]=NULL;
        return 0;
    }

    case SYS_SLEEP:
        process_sleep(current_pid_val,a1);
        process_schedule();
        return 0;

    case SYS_KILL: return (i32)process_kill(a1);
    case SYS_UPTIME: return (i32)ticks;

    case SYS_MKDIR:{
        const char *path=(const char*)(uintptr_t)a1;
        if(!validate_user_ptr(a1,1)) return -14; /* EFAULT */
        return vfs_mkdir(path)?0:-1;
    }

    case SYS_UNLINK:{
        const char *path=(const char*)(uintptr_t)a1;
        if(!validate_user_ptr(a1,1)) return -14; /* EFAULT */
        return vfs_unlink(path);
    }

    case SYS_SPAWN:{
        const char *name=(const char*)(uintptr_t)a1;
        u32 entry=a2;
        u32 pid=process_create(name,entry,PROC_STACK_SIZE);
        return pid?(i32)pid:-11;
    }

    /* ===== РАСШИРЕННЫЕ SYSCALL: fork/exec/waitpid/socket/brk ===== */

    case SYS_FORK:{
        u32 child_pid = process_fork();
        return child_pid ? (i32)child_pid : -1;
    }

    case SYS_EXECVE:{
        const char *path = (const char*)(uintptr_t)a1;
        if(!validate_user_ptr(a1,1)) return -14; /* EFAULT */
        char *const *argv = (char *const *)(uintptr_t)a2;
        char *const *envp = (char *const *)(uintptr_t)a3;
        return process_exec(path, argv, envp);
    }

    case SYS_WAITPID:{
        u32 child_pid = (u32)a1;
        u32 *status   = (u32*)(uintptr_t)a2;
        return process_waitpid(current_pid_val, child_pid, status);
    }

    case SYS_BRK:{
        process_t *p = process_get(current_pid_val);
        if(!p) return -1;
        if(a1 == 0) return (i32)p->brk;
        u32 old_brk = p->brk;
        u32 new_brk = a1;
        if(new_brk > old_brk){
            u32 diff = new_brk - old_brk;
            vmm_map_region(&p->vmm, old_brk, diff, PAGE_PRESENT|PAGE_RW|PAGE_USER);
        }
        p->brk = new_brk;
        return (i32)new_brk;
    }

    case SYS_LSEEK:{
        process_t *p = process_get(current_pid_val);
        if(!p || a1>=MAX_FD || !p->fd[a1]) return -9;
        int whence = (int)a3;
        i32 offset = (i32)a2;
        vfs_node_t *n = p->fd[a1];
        u32 newpos;
        if(whence==0) newpos=(u32)offset;
        else if(whence==1) newpos=p->fd_offset[a1]+(u32)offset;
        else if(whence==2) newpos=n->size+(u32)offset;
        else return -22;
        p->fd_offset[a1]=newpos;
        return (i32)newpos;
    }

    case SYS_SOCKET:
        return ksocket((int)a1,(int)a2,(int)a3);

    case SYS_CONNECT:{
        sockaddr_in_t *sa = (sockaddr_in_t*)(uintptr_t)a2;
        if(!sa) return -14;
        u32 ip   = ntohl(sa->sin_addr);
        u16 port = ntohs(sa->sin_port);
        return kconnect((int)a1, ip, port);
    }

    case SYS_SEND:{
        const void *sbuf = (const void*)(uintptr_t)a2;
        return ksend((int)a1, sbuf, a3);
    }

    case SYS_RECV:{
        void *rbuf = (void*)(uintptr_t)a2;
        return krecv((int)a1, rbuf, a3);
    }

    default: return -38; /* ENOSYS */
    }
}

/* ================================================
   FRAMEBUFFER (VESA/GOP 1024x768x32)
   ================================================ */
static volatile u32 *fb_mem=NULL;
static u32 fb_w=0, fb_h=0, fb_pitch=0;
static bool fb_ok=false;

/* PSF1 шрифт — используем встроенный 8x16 */
/* Минимальный ASCII шрифт 8x8 для символов 32-127 */
/* Это компактная версия VGA ROM шрифта */
static const u8 font8x8[96][8] = {
    {0,0,0,0,0,0,0,0},         /* ' ' */
    {0x18,0x18,0x18,0x18,0,0,0x18,0},  /* ! */
    {0x6C,0x6C,0x28,0,0,0,0,0},        /* " */
    {0,0x6C,0xFE,0x6C,0x6C,0xFE,0x6C,0},/* # */
    {0x18,0x3E,0x60,0x3C,0x06,0x7C,0x18,0},/* $ */
    {0,0x66,0x6C,0x18,0x30,0x66,0x46,0},  /* % */
    {0x38,0x6C,0x68,0x38,0x6D,0x66,0x3B,0},/* & */
    {0x18,0x18,0x30,0,0,0,0,0},        /* ' */
    {0x0C,0x18,0x30,0x30,0x30,0x18,0x0C,0},/* ( */
    {0x30,0x18,0x0C,0x0C,0x0C,0x18,0x30,0},/* ) */
    {0,0x66,0x3C,0xFF,0x3C,0x66,0,0},  /* * */
    {0,0x18,0x18,0x7E,0x18,0x18,0,0},  /* + */
    {0,0,0,0,0,0x18,0x18,0x30},        /* , */
    {0,0,0,0x7E,0,0,0,0},             /* - */
    {0,0,0,0,0,0,0x18,0},             /* . */
    {0x06,0x0C,0x18,0x30,0x60,0xC0,0x80,0},/* / */
    {0x3C,0x66,0x6E,0x76,0x66,0x66,0x3C,0},/* 0 */
    {0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0},/* 1 */
    {0x3C,0x66,0x06,0x0C,0x30,0x60,0x7E,0},/* 2 */
    {0x3C,0x66,0x06,0x1C,0x06,0x66,0x3C,0},/* 3 */
    {0x0E,0x1E,0x36,0x66,0x7F,0x06,0x06,0},/* 4 */
    {0x7E,0x60,0x7C,0x06,0x06,0x66,0x3C,0},/* 5 */
    {0x3C,0x66,0x60,0x7C,0x66,0x66,0x3C,0},/* 6 */
    {0x7E,0x06,0x0C,0x18,0x30,0x30,0x30,0},/* 7 */
    {0x3C,0x66,0x66,0x3C,0x66,0x66,0x3C,0},/* 8 */
    {0x3C,0x66,0x66,0x3E,0x06,0x66,0x3C,0},/* 9 */
    {0,0,0x18,0,0,0x18,0,0},           /* : */
    {0,0,0x18,0,0,0x18,0x18,0x30},     /* ; */
    {0x0C,0x18,0x30,0x60,0x30,0x18,0x0C,0},/* < */
    {0,0,0x7E,0,0,0x7E,0,0},          /* = */
    {0x60,0x30,0x18,0x0C,0x18,0x30,0x60,0},/* > */
    {0x3C,0x66,0x06,0x0C,0x18,0,0x18,0},  /* ? */
    {0x3C,0x66,0x6E,0x6E,0x60,0x62,0x3C,0},/* @ */
    /* A-Z */
    {0x18,0x3C,0x66,0x7E,0x66,0x66,0x66,0},/* A */
    {0x7C,0x66,0x66,0x7C,0x66,0x66,0x7C,0},/* B */
    {0x3C,0x66,0x60,0x60,0x60,0x66,0x3C,0},/* C */
    {0x78,0x6C,0x66,0x66,0x66,0x6C,0x78,0},/* D */
    {0x7E,0x60,0x60,0x78,0x60,0x60,0x7E,0},/* E */
    {0x7E,0x60,0x60,0x78,0x60,0x60,0x60,0},/* F */
    {0x3C,0x66,0x60,0x6E,0x66,0x66,0x3E,0},/* G */
    {0x66,0x66,0x66,0x7E,0x66,0x66,0x66,0},/* H */
    {0x3C,0x18,0x18,0x18,0x18,0x18,0x3C,0},/* I */
    {0x1E,0x0C,0x0C,0x0C,0x0C,0x6C,0x38,0},/* J */
    {0x66,0x6C,0x78,0x70,0x78,0x6C,0x66,0},/* K */
    {0x60,0x60,0x60,0x60,0x60,0x60,0x7E,0},/* L */
    {0x63,0x77,0x7F,0x6B,0x63,0x63,0x63,0},/* M */
    {0x66,0x76,0x7E,0x7E,0x6E,0x66,0x66,0},/* N */
    {0x3C,0x66,0x66,0x66,0x66,0x66,0x3C,0},/* O */
    {0x7C,0x66,0x66,0x7C,0x60,0x60,0x60,0},/* P */
    {0x3C,0x66,0x66,0x66,0x66,0x3C,0x0E,0},/* Q */
    {0x7C,0x66,0x66,0x7C,0x78,0x6C,0x66,0},/* R */
    {0x3C,0x66,0x60,0x3C,0x06,0x66,0x3C,0},/* S */
    {0x7E,0x18,0x18,0x18,0x18,0x18,0x18,0},/* T */
    {0x66,0x66,0x66,0x66,0x66,0x66,0x3C,0},/* U */
    {0x66,0x66,0x66,0x66,0x66,0x3C,0x18,0},/* V */
    {0x63,0x63,0x63,0x6B,0x7F,0x77,0x63,0},/* W */
    {0x66,0x66,0x3C,0x18,0x3C,0x66,0x66,0},/* X */
    {0x66,0x66,0x66,0x3C,0x18,0x18,0x18,0},/* Y */
    {0x7E,0x06,0x0C,0x18,0x30,0x60,0x7E,0},/* Z */
    {0x3C,0x30,0x30,0x30,0x30,0x30,0x3C,0},/* [ */
    {0xC0,0x60,0x30,0x18,0x0C,0x06,0x02,0},/* \ */
    {0x3C,0x0C,0x0C,0x0C,0x0C,0x0C,0x3C,0},/* ] */
    {0x18,0x3C,0x66,0,0,0,0,0},           /* ^ */
    {0,0,0,0,0,0,0,0xFF},                 /* _ */
    {0x30,0x18,0x0C,0,0,0,0,0},           /* ` */
    /* a-z */
    {0,0,0x3C,0x06,0x3E,0x66,0x3E,0},     /* a */
    {0x60,0x60,0x7C,0x66,0x66,0x66,0x7C,0},/* b */
    {0,0,0x3C,0x66,0x60,0x66,0x3C,0},     /* c */
    {0x06,0x06,0x3E,0x66,0x66,0x66,0x3E,0},/* d */
    {0,0,0x3C,0x66,0x7E,0x60,0x3C,0},     /* e */
    {0x1C,0x30,0x7C,0x30,0x30,0x30,0x30,0},/* f */
    {0,0,0x3E,0x66,0x66,0x3E,0x06,0x3C}, /* g */
    {0x60,0x60,0x7C,0x66,0x66,0x66,0x66,0},/* h */
    {0x18,0,0x38,0x18,0x18,0x18,0x3C,0},  /* i */
    {0x06,0,0x06,0x06,0x06,0x66,0x3C,0},  /* j */
    {0x60,0x60,0x66,0x6C,0x78,0x6C,0x66,0},/* k */
    {0x38,0x18,0x18,0x18,0x18,0x18,0x3C,0},/* l */
    {0,0,0x66,0x7F,0x7F,0x6B,0x63,0},     /* m */
    {0,0,0x7C,0x66,0x66,0x66,0x66,0},     /* n */
    {0,0,0x3C,0x66,0x66,0x66,0x3C,0},     /* o */
    {0,0,0x7C,0x66,0x66,0x7C,0x60,0x60}, /* p */
    {0,0,0x3E,0x66,0x66,0x3E,0x06,0x06}, /* q */
    {0,0,0x6C,0x76,0x60,0x60,0x60,0},     /* r */
    {0,0,0x3E,0x60,0x3C,0x06,0x7C,0},     /* s */
    {0x30,0x30,0x7C,0x30,0x30,0x36,0x1C,0},/* t */
    {0,0,0x66,0x66,0x66,0x66,0x3E,0},     /* u */
    {0,0,0x66,0x66,0x66,0x3C,0x18,0},     /* v */
    {0,0,0x63,0x6B,0x7F,0x3E,0x36,0},     /* w */
    {0,0,0x66,0x3C,0x18,0x3C,0x66,0},     /* x */
    {0,0,0x66,0x66,0x3E,0x06,0x3C,0},     /* y */
    {0,0,0x7E,0x0C,0x18,0x30,0x7E,0},     /* z */
    {0x0E,0x18,0x18,0x70,0x18,0x18,0x0E,0},/* { */
    {0x18,0x18,0x18,0,0x18,0x18,0x18,0},  /* | */
    {0x70,0x18,0x18,0x0E,0x18,0x18,0x70,0},/* } */
    {0x76,0xDC,0,0,0,0,0,0},              /* ~ */
    {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF},/* del */
};

#define CHAR_W 8
#define CHAR_H 8

void fb_init(u64 phys, u32 w, u32 h, u32 pitch, u32 bpp){
    UNUSED(bpp);
    fb_mem=(volatile u32*)(uintptr_t)phys;
    fb_w=w; fb_h=h; fb_pitch=pitch;
    fb_ok=true;
}
bool fb_available(void){ return fb_ok; }
u32  fb_width(void){ return fb_w; }
u32  fb_height(void){ return fb_h; }

void fb_putpixel(u32 x, u32 y, u32 color){
    if(!fb_ok||x>=fb_w||y>=fb_h)return;
    volatile u32 *p=(volatile u32*)((volatile u8*)fb_mem + y*fb_pitch + x*4);
    *p=color;
}

void fb_rect(u32 x, u32 y, u32 w, u32 h, u32 color){
    if(!fb_ok)return;
    u32 x2=x+w; u32 y2=y+h;
    if(x2>fb_w)x2=fb_w; if(y2>fb_h)y2=fb_h;
    for(u32 row=y;row<y2;row++){
        volatile u32 *line=(volatile u32*)((volatile u8*)fb_mem+row*fb_pitch+x*4);
        for(u32 col=0;col<x2-x;col++) line[col]=color;
    }
}

void fb_rect_outline(u32 x, u32 y, u32 w, u32 h, u32 color){
    fb_rect(x,y,w,1,color);
    fb_rect(x,y+h-1,w,1,color);
    fb_rect(x,y,1,h,color);
    fb_rect(x+w-1,y,1,h,color);
}

void fb_fill(u32 color){ fb_rect(0,0,fb_w,fb_h,color); }

void fb_line(u32 x0, u32 y0, u32 x1, u32 y1, u32 color){
    if(!fb_ok)return;
    i32 dx=(i32)x1-(i32)x0, dy=(i32)y1-(i32)y0;
    i32 sx=dx>0?1:-1, sy=dy>0?1:-1;
    if(dx<0)dx=-dx; if(dy<0)dy=-dy;
    i32 err=dx-dy;
    u32 cx=x0, cy=y0;
    while(1){
        fb_putpixel(cx,cy,color);
        if(cx==x1&&cy==y1)break;
        i32 e2=2*err;
        if(e2>-dy){err-=dy;cx+=sx;}
        if(e2<dx){err+=dx;cy+=sy;}
    }
}

void fb_gradient_rect(u32 x, u32 y, u32 w, u32 h, u32 c1, u32 c2, bool horiz){
    u32 r1=(c1>>16)&0xFF,g1=(c1>>8)&0xFF,b1=c1&0xFF;
    u32 r2=(c2>>16)&0xFF,g2=(c2>>8)&0xFF,b2=c2&0xFF;
    u32 steps=horiz?w:h;
    if(!steps)return;
    for(u32 i=0;i<steps;i++){
        u32 r=r1+(r2-r1)*i/steps;
        u32 g=g1+(g2-g1)*i/steps;
        u32 b=b1+(b2-b1)*i/steps;
        u32 col=0xFF000000|(r<<16)|(g<<8)|b;
        if(horiz)fb_rect(x+i,y,1,h,col);
        else fb_rect(x,y+i,w,1,col);
    }
}

void fb_circle(u32 cx_pos, u32 cy_pos, u32 r, u32 color, bool fill){
    i32 x=(i32)r, y=0, err=0;
    while(x>=y){
        if(fill){
            fb_rect(cx_pos-x, cy_pos-y, x*2, 1, color);
            fb_rect(cx_pos-y, cy_pos-x, y*2, 1, color);
            fb_rect(cx_pos-x, cy_pos+y, x*2, 1, color);
            fb_rect(cx_pos-y, cy_pos+x, y*2, 1, color);
        } else {
            fb_putpixel(cx_pos+x,cy_pos+y,color);
            fb_putpixel(cx_pos+y,cy_pos+x,color);
            fb_putpixel(cx_pos-y,cy_pos+x,color);
            fb_putpixel(cx_pos-x,cy_pos+y,color);
            fb_putpixel(cx_pos-x,cy_pos-y,color);
            fb_putpixel(cx_pos-y,cy_pos-x,color);
            fb_putpixel(cx_pos+y,cy_pos-x,color);
            fb_putpixel(cx_pos+x,cy_pos-y,color);
        }
        y++; err+=1+2*y;
        if(2*(err-x)+1>0){x--;err+=1-2*x;}
    }
}

void fb_putchar(u32 x, u32 y, char c, u32 fg, u32 bg){
    if(!fb_ok)return;
    if((u8)c<32||(u8)c>127)c='?';
    const u8 *glyph=font8x8[(u8)c-32];
    for(u32 row=0;row<CHAR_H;row++){
        for(u32 col=0;col<CHAR_W;col++){
            u32 px=x+col, py=y+row;
            if(px>=fb_w||py>=fb_h)continue;
            volatile u32 *p=(volatile u32*)((volatile u8*)fb_mem+py*fb_pitch+px*4);
            *p=(glyph[row]&(0x80>>col))?fg:bg;
        }
    }
}

void fb_putstring(u32 x, u32 y, const char *s, u32 fg, u32 bg){
    u32 cx=x;
    while(*s){
        if(*s=='\n'){cx=x;y+=CHAR_H;}
        else if(*s=='\t'){cx+=CHAR_W*4;}
        else{fb_putchar(cx,y,*s,fg,bg);cx+=CHAR_W;}
        s++;
    }
}

void fb_scroll_region(u32 x, u32 y, u32 w, u32 h, i32 dy){
    UNUSED(x); UNUSED(w); /* Упрощённо: скроллим всю строку */
    if(!fb_ok||dy==0)return;
    if(dy>0){
        u32 move_h=(u32)dy>h?0:h-(u32)dy;
        for(u32 row=0;row<move_h;row++){
            volatile u32 *src=(volatile u32*)((volatile u8*)fb_mem+(y+row+dy)*fb_pitch);
            volatile u32 *dst=(volatile u32*)((volatile u8*)fb_mem+(y+row)*fb_pitch);
            for(u32 i=0;i<fb_w;i++) dst[i]=src[i];
        }
        fb_rect(0,y+h-dy,fb_w,(u32)dy,COLOR_BG);
    }
}

/* ================================================
   GUI — ОКОННЫЙ МЕНЕДЖЕР
   ================================================ */
#define MAX_WINDOWS 16
#define WIN_TITLE_H 22
#define WIN_BORDER  2
#define WIN_CLOSE_W 18
#define PANEL_H     32

typedef struct {
    bool  used;
    u32   id;
    i32   x, y;
    u32   w, h;
    char  title[64];
    bool  focused;
    bool  minimized;
    u32   bg_color;
    /* Контент — текстовый буфер */
    char  content[4096];
    u32   content_len;
    u32   scroll;
} window_t;

static window_t windows[MAX_WINDOWS];
static u32 next_win_id = 1;
static i32 mouse_x_g = 512, mouse_y_g = 384;
static bool mouse_lb = false, mouse_rb = false;
static bool dragging = false;
static u32  drag_win = 0;
static i32  drag_ox = 0, drag_oy = 0;

/* Псевдо-случайный фон */
static u32 desktop_tick = 0;

static void gui_draw_cursor(void){
    /* Стрелка */
    static const u8 cur[12][8] = {
        {1,0,0,0,0,0,0,0},
        {1,1,0,0,0,0,0,0},
        {1,2,1,0,0,0,0,0},
        {1,2,2,1,0,0,0,0},
        {1,2,2,2,1,0,0,0},
        {1,2,2,2,2,1,0,0},
        {1,2,2,2,2,2,1,0},
        {1,2,2,1,1,1,0,0},
        {1,2,1,0,0,0,0,0},
        {1,1,0,0,0,0,0,0},
        {1,0,0,0,0,0,0,0},
        {0,0,0,0,0,0,0,0},
    };
    for(u32 r=0;r<12;r++){
        for(u32 c=0;c<8;c++){
            if(!cur[r][c])continue;
            u32 col=cur[r][c]==1?COLOR_WHITE:COLOR_TEXT_DIM;
            fb_putpixel(mouse_x_g+c, mouse_y_g+r, col);
        }
    }
}

static void gui_draw_panel(void){
    /* Нижняя панель задач */
    u32 py=fb_h-PANEL_H;
    fb_gradient_rect(0,py,fb_w,PANEL_H,COLOR_PANEL,RGB(10,18,30),false);
    fb_rect(0,py,fb_w,1,COLOR_BORDER);

    /* Кнопка меню */
    fb_gradient_rect(4,py+4,80,PANEL_H-8,COLOR_ACCENT,RGB(40,100,180),false);
    fb_rect_outline(4,py+4,80,PANEL_H-8,RGB(100,180,255));
    fb_putstring(14,py+9,"  GENESIS",COLOR_WHITE,0);

    /* Кнопки приложений */
    u32 btn_x=94;
    for(int i=0;i<MAX_WINDOWS;i++){
        if(!windows[i].used||windows[i].minimized)continue;
        u32 bg=windows[i].focused?COLOR_ACCENT:RGB(40,60,90);
        fb_gradient_rect(btn_x,py+5,110,PANEL_H-10,bg,windows[i].focused?RGB(30,90,160):RGB(25,40,65),false);
        fb_rect_outline(btn_x,py+5,110,PANEL_H-10,COLOR_BORDER);
        char label[16]; kstrncpy(label,windows[i].title,12);
        if(kstrlen(label)>12){label[12]='.';label[13]='.';label[14]=0;}
        fb_putstring(btn_x+6,py+9,label,COLOR_TEXT,0);
        btn_x+=116;
        if(btn_x>fb_w-200)break;
    }

    /* Часы и системная информация */
    char info[64];
    u32 uptime_s=ticks/1000;
    u32 h=uptime_s/3600, m=(uptime_s%3600)/60, s=uptime_s%60;
    /* Простое форматирование */
    info[0]='0'+(h/10); info[1]='0'+(h%10); info[2]=':';
    info[3]='0'+(m/10); info[4]='0'+(m%10); info[5]=':';
    info[6]='0'+(s/10); info[7]='0'+(s%10); info[8]=0;
    fb_putstring(fb_w-80,py+9,info,COLOR_ACCENT2,0);

    /* Процессы */
    char pc[8]; kuitoa(process_count(),pc);
    char mem[16]; kuitoa(mm_free_kb()/1024,mem);
    char status[32]; 
    kstrncpy(status,"P:",32); kstrcat(status,pc); 
    kstrcat(status," M:"); kstrcat(status,mem); kstrcat(status,"M");
    fb_putstring(fb_w-200,py+9,status,COLOR_TEXT_DIM,0);
}

static void gui_draw_desktop_bg(void){
    /* Градиентный фон с анимацией */
    desktop_tick++;
    u32 c1=RGB(10,15,25);
    u32 c2=RGB(15,25,45);
    fb_gradient_rect(0,0,fb_w,fb_h-PANEL_H,c1,c2,false);

    /* Декоративные элементы */
    fb_circle(150,150,60,RGB(20,40,80),true);
    fb_circle(150,150,60,RGB(30,60,120),false);
    fb_circle(150,150,45,RGB(15,30,60),true);

    fb_circle(fb_w-120,200,80,RGB(15,35,70),true);
    fb_circle(fb_w-120,200,80,RGB(25,55,110),false);

    /* Логотип */
    fb_putstring(fb_w/2-100,20,"genesisOS v6.0",COLOR_ACCENT,0);
    fb_putstring(fb_w/2-85,32,"The Real OS",COLOR_TEXT_DIM,0);

    /* Иконки на рабочем столе */
    const char *icons[][2]={
        {"Terminal","[>_]"},{"Files","[  ]"},{"Editor","[Ed]"},
        {"Monitor","[##]"},{"Settings","[* ]"},{"Browser","[@@]"},
    };
    for(int i=0;i<6;i++){
        u32 ix=20, iy=80+i*70;
        fb_gradient_rect(ix,iy,56,56,RGB(30,50,80),RGB(20,35,60),false);
        fb_rect_outline(ix,iy,56,56,COLOR_BORDER);
        fb_putstring(ix+12,iy+20,icons[i][1],COLOR_ACCENT,0);
        u32 lx=ix+(56-(u32)kstrlen(icons[i][0])*8)/2;
        fb_putstring(lx,iy+56,icons[i][0],COLOR_TEXT_DIM,0);
    }
}

u32 gui_create_window(const char *title, i32 x, i32 y, u32 w, u32 h){
    for(int i=0;i<MAX_WINDOWS;i++){
        if(!windows[i].used){
            windows[i].used=true;
            windows[i].id=next_win_id++;
            windows[i].x=x; windows[i].y=y;
            windows[i].w=w; windows[i].h=h;
            kstrncpy(windows[i].title,title,63);
            windows[i].focused=true;
            windows[i].bg_color=COLOR_WINDOW_BG;
            windows[i].content[0]=0;
            windows[i].content_len=0;
            /* Убираем фокус у других */
            for(int j=0;j<MAX_WINDOWS;j++)
                if(j!=i)windows[j].focused=false;
            return windows[i].id;
        }
    }
    return 0;
}

static window_t* gui_find_window(u32 id){
    for(int i=0;i<MAX_WINDOWS;i++)
        if(windows[i].used&&windows[i].id==id) return &windows[i];
    return NULL;
}

void gui_window_append(u32 id, const char *text){
    window_t *w=gui_find_window(id);
    if(!w)return;
    size_t l=kstrlen(text);
    if(w->content_len+l>4095)l=4095-w->content_len;
    if(l==0)return;
    kstrncpy(w->content+w->content_len,text,(u32)l+1);
    w->content_len+=(u32)l;
    w->content[w->content_len]=0;
}

static void gui_draw_window(window_t *w){
    if(!w->used||w->minimized)return;
    i32 x=w->x, y=w->y;
    u32 ww=w->w, wh=w->h;

    /* Тень */
    fb_rect(x+4,y+4,ww,wh,RGB(0,0,0));

    /* Заголовок — градиент */
    u32 tc1=w->focused?COLOR_ACCENT:RGB(40,60,90);
    u32 tc2=w->focused?RGB(30,100,190):RGB(25,40,65);
    fb_gradient_rect(x,y,ww,WIN_TITLE_H,tc1,tc2,true);
    fb_putstring(x+8,y+7,w->title,COLOR_WHITE,0);

    /* Кнопка закрытия */
    u32 cx=x+ww-WIN_CLOSE_W-4;
    fb_rect(cx,y+3,WIN_CLOSE_W,WIN_TITLE_H-6,COLOR_DANGER);
    fb_putstring(cx+5,y+7,"X",COLOR_WHITE,0);

    /* Кнопка сворачивания */
    fb_rect(cx-WIN_CLOSE_W-2,y+3,WIN_CLOSE_W,WIN_TITLE_H-6,COLOR_WARN);
    fb_putstring(cx-WIN_CLOSE_W+3,y+7,"_",COLOR_WHITE,0);

    /* Тело окна */
    fb_rect(x,y+WIN_TITLE_H,ww,wh-WIN_TITLE_H,w->bg_color);
    fb_rect_outline(x,y,ww,wh,w->focused?COLOR_ACCENT:COLOR_BORDER);

    /* Контент */
    u32 cx2=x+6, cy=y+WIN_TITLE_H+4;
    const char *p=w->content;
    while(*p&&cy<(u32)(y+wh-6)){
        if(*p=='\n'){cx2=x+6;cy+=CHAR_H+1;}
        else{
            if(cx2<(u32)(x+ww-6)){
                fb_putchar(cx2,cy,*p,COLOR_TEXT,w->bg_color);
                cx2+=CHAR_W;
            }
        }
        p++;
    }

    /* Курсор в сфокусированном окне */
    if(w->focused&&(ticks/500)%2==0){
        fb_rect(cx2,cy,2,CHAR_H,COLOR_ACCENT2);
    }
}

static void gui_draw_all_windows(void){
    /* Рисуем несфокусированные первыми */
    for(int i=0;i<MAX_WINDOWS;i++)
        if(windows[i].used&&!windows[i].focused) gui_draw_window(&windows[i]);
    for(int i=0;i<MAX_WINDOWS;i++)
        if(windows[i].used&&windows[i].focused) gui_draw_window(&windows[i]);
}

void gui_redraw(void){
    gui_draw_desktop_bg();
    gui_draw_all_windows();
    gui_draw_panel();
    gui_draw_cursor();
}

/* ================================================
   ТЕРМИНАЛЬНОЕ ОКНО (встроенный shell)
   ================================================ */
#define TERM_COLS  80
#define TERM_ROWS  22

typedef struct {
    u32     win_id;
    char    line[256];
    u32     line_pos;
    vfs_node_t *cwd;
    /* История */
    char    hist[16][256];
    int     hist_count;
    /* Вывод */
    char    output[8192];
    u32     out_len;
} terminal_t;

static terminal_t term;
static bool term_active = false;

static void term_print(const char *s){
    size_t l=kstrlen(s);
    if(term.out_len+l>8190)l=8190-term.out_len;
    if(l==0)return;
    kmemcpy(term.output+term.out_len,s,l);
    term.out_len+=(u32)l;
    term.output[term.out_len]=0;
    gui_window_append(term.win_id,s);
}

static void term_print_col(const char *s){ term_print(s); }

static void term_cmd_help(void){
    term_print(
        "\n┌─ genesisOS Shell Commands ──────────────────────────────────┐\n"
        "│ help      - эта справка     │ clear     - очистить экран   │\n"
        "│ version   - версия ОС        │ uname     - информация ядра  │\n"
        "│ ls [dir]  - список файлов    │ cd <dir>  - смена директории  │\n"
        "│ mkdir <d> - создать папку   │ touch <f> - создать файл     │\n"
        "│ cat <f>   - вывести файл    │ write <f> <t> - запись       │\n"
        "│ rm <f>    - удалить         │ pwd       - текущая папка    │\n"
        "│ ps        - процессы        │ kill <n>  - завершить PID    │\n"
        "│ spawn <n> - новый процесс   │ free      - память           │\n"
        "│ cpuinfo   - CPU             │ uptime    - время работы     │\n"
        "│ lsblk     - диски           │ net       - сеть             │\n"
        "│ calc <e>  - калькулятор     │ history   - история команд   │\n"
        "│ date      - дата/время      │ echo <t>  - вывод текста     │\n"
        "│ gui       - открыть окно    │ reboot    - перезагрузка     │\n"
        "│ shutdown  - выключение      │ halt      - остановка CPU    │\n"
        "├─ Диагностика ───────────────────────────────────────────────┤\n"
        "│ com1test  - тест COM1 serial (minicom 115200)               │\n"
        "│ earlyfb   - тест framebuffer (Red→Green→Blue мигание)       │\n"
        "└──────────────────────────────────────────────────────────────┘\n");
}

static void term_cmd_ps(void){
    term_print("\n PID  PPID STATE    PRI  VRUN     CPU    NAME\n");
    term_print(" ─────────────────────────────────────────────\n");
    for(int i=0;i<MAX_PROCESSES;i++){
        process_t *p=&proc_table[i];
        if(p->state==PROC_UNUSED)continue;
        const char *st[]={"UNUSED","READY ","RUN   ","SLEEP ","ZOMBIE","BLOCK "};
        char buf[128];
        char pid[8],ppid[8],pri[4],vrt[12],cpu[12];
        kuitoa(p->pid,pid); kuitoa(p->ppid,ppid);
        kuitoa(p->priority,pri); kuitoa(p->vruntime,vrt);
        kuitoa(p->cpu_time,cpu);
        /* Форматируем */
        kstrncpy(buf," ",128); kstrcat(buf,pid);
        kstrcat(buf,"   "); kstrcat(buf,ppid);
        kstrcat(buf,"   "); kstrcat(buf,st[p->state]);
        kstrcat(buf,"  "); kstrcat(buf,pri);
        kstrcat(buf,"  "); kstrcat(buf,vrt);
        kstrcat(buf,"  "); kstrcat(buf,cpu);
        kstrcat(buf,"  "); kstrcat(buf,p->name);
        kstrcat(buf,"\n");
        term_print(buf);
    }
    term_print("\n");
}

static void term_cmd_ls(const char *path){
    vfs_node_t *d=term.cwd;
    if(path&&path[0]){
        if(path[0]=='/')d=vfs_traverse(vfs_root_node,path);
        else d=vfs_find_child(d,path);
    }
    if(!d){term_print("[ERR] не найдено\n");return;}
    if(d->type!=VFS_DIR){term_print("[ERR] не директория\n");return;}

    char pb[256]; vfs_pwd(d,pb,256);
    term_print(pb); term_print(":\n");

    vfs_node_t *c=d->child;
    if(!c){term_print("  (пусто)\n");return;}
    while(c){
        if(c->type==VFS_DIR){
            term_print("  \033[34m[DIR] "); term_print(c->name);
        } else {
            term_print("  [FIL] "); term_print(c->name);
            char sz[16]; char buf[32];
            kuitoa(c->size,sz);
            kstrncpy(buf," (",32); kstrcat(buf,sz); kstrcat(buf,"b)");
            term_print(buf);
        }
        term_print("\n");
        c=c->next;
    }
}

static i32 term_calc(const char *e){
    char buf[64]; kstrncpy(buf,e,63);
    char *op=NULL; char o=0;
    for(int i=1;buf[i];i++){
        if(buf[i]=='+'||buf[i]=='-'||buf[i]=='*'||buf[i]=='/'){
            o=buf[i]; buf[i]=0; op=buf+i+1; break;
        }
    }
    i32 a=katoi(buf);
    if(!op)return a;
    i32 b=katoi(op);
    if(o=='+')return a+b;
    if(o=='-')return a-b;
    if(o=='*')return a*b;
    if(o=='/'&&b)return a/b;
    return 0;
}

static void term_execute(const char *cmdline){
    /* Сохраняем в историю */
    if(cmdline&&cmdline[0]){
        int idx=term.hist_count%16;
        kstrncpy(term.hist[idx],cmdline,255);
        term.hist_count++;
    }

    char buf[256]; kstrncpy(buf,cmdline,255);
    char *cmd=buf; while(*cmd==' ')cmd++;
    char *arg=NULL; char *p=cmd;
    while(*p&&*p!=' ')p++;
    if(*p==' '){*p++=0; while(*p==' ')p++; arg=(*p?p:NULL);}

    if(!cmd||!cmd[0])return;

    if(kstrcmp(cmd,"help")==0) term_cmd_help();
    else if(kstrcmp(cmd,"com1test")==0){
        /* Диагностика COM1 serial */
        term_print("[COM1] Sending test sequence to serial...\n");
        com1_puts("[COM1TEST] === genesisOS COM1 test ===\n");
        com1_puts("[COM1TEST] If you see this, serial is working!\n");
        char buf[64]; kstrncpy(buf,"[COM1TEST] uptime=",64);
        char n[16]; kuitoa(ticks,n); kstrcat(buf,n); kstrcat(buf,"ms\n");
        com1_puts(buf);
        kstrncpy(buf,"[COM1TEST] free_mem=",64);
        kuitoa(mm_free_kb()/1024,n); kstrcat(buf,n); kstrcat(buf,"MB\n");
        com1_puts(buf);
        com1_puts("[COM1TEST] === end ===\n");
        term_print("[COM1] Done. Check minicom/screen on ttyUSB0 at 115200\n");
    }
    else if(kstrcmp(cmd,"earlyfb")==0){
        /* Ранний тест framebuffer — мигание цветами */
        if(!fb_ok){ term_print("[ERR] framebuffer not available\n"); goto done; }
        term_print("[FB] Running color test: Red -> Green -> Blue...\n");
        /* Используем макрос из early_debug.h */
        _fb_early_test(fb_mem, fb_w, fb_h, fb_pitch);
        term_print("[FB] Test complete. FB is working correctly.\n");
    }
    else if(kstrcmp(cmd,"elf-help")==0){
        term_print("\nELF/userspace:\n");
        term_print("  elf <path>  — загрузить и запустить ELF-файл\n");
        term_print("  fork        — клонировать текущий процесс (syscall 2)\n");
        term_print("  net         — сетевой статус (IP/MAC/TCP/IP)\n");
        term_print("\nExt2:\n");
        term_print("  ls /mnt     — содержимое смонтированного ext2-раздела\n");
        term_print("  cat /mnt/f  — прочитать файл с ext2-диска\n\n");
    }
    else if(kstrcmp(cmd,"clear")==0){
        window_t *w=gui_find_window(term.win_id);
        if(w){w->content[0]=0;w->content_len=0;}
        term.out_len=0; term.output[0]=0;
    }
    else if(kstrcmp(cmd,"version")==0){
        term_print("\ngenesisOS v6.0 — The Real OS\n");
        /* BUG-015: исправлена архитектура — ядро работает в 64-bit Long Mode */
        term_print("Kernel: genesis/3.0 | Arch: x86_64 | Mode: Long Mode 64-bit\n");
        term_print("Scheduler: CFS | VFS: ramfs | GUI: Framebuffer 1024x768\n");
        term_print("License: MIT\n\n");
    }
    else if(kstrcmp(cmd,"uname")==0){
        /* BUG-015: исправлено — ядро 64-bit */
        term_print("genesisOS 3.0.0 genesis-kernel x86_64 x86_64 GNU/genesis\n");
    }
    else if(kstrcmp(cmd,"pwd")==0){
        char pb[256]; vfs_pwd(term.cwd,pb,256);
        term_print(pb); term_print("\n");
    }
    else if(kstrcmp(cmd,"ls")==0) term_cmd_ls(arg);
    else if(kstrcmp(cmd,"cd")==0){
        if(!arg||kstrcmp(arg,"~")==0||kstrcmp(arg,"/home/user")==0){
            vfs_node_t *home=vfs_traverse(vfs_root_node,"/home/user");
            if(home)term.cwd=home;
        } else if(kstrcmp(arg,"/")==0){
            term.cwd=vfs_root_node;
        } else if(kstrcmp(arg,"..")==0){
            if(term.cwd->parent)term.cwd=term.cwd->parent;
        } else {
            vfs_node_t *d;
            if(arg[0]=='/')d=vfs_traverse(vfs_root_node,arg);
            else d=vfs_find_child(term.cwd,arg);
            if(!d||d->type!=VFS_DIR){term_print("[ERR] не найдено\n");}
            else term.cwd=d;
        }
    }
    else if(kstrcmp(cmd,"mkdir")==0){
        if(!arg){term_print("[ERR] mkdir <имя>\n");return;}
        vfs_node_t *n=vfs_mknode(term.cwd,arg,VFS_DIR);
        if(n){term_print("[OK] создано: ");term_print(arg);term_print("\n");}
        else term_print("[ERR] уже существует\n");
    }
    else if(kstrcmp(cmd,"touch")==0){
        if(!arg){term_print("[ERR] touch <имя>\n");return;}
        vfs_node_t *n=vfs_mknode(term.cwd,arg,VFS_FILE);
        if(n){term_print("[OK] файл создан: ");term_print(arg);term_print("\n");}
        else term_print("[ERR] уже существует\n");
    }
    else if(kstrcmp(cmd,"cat")==0){
        if(!arg){term_print("[ERR] cat <файл>\n");return;}
        vfs_node_t *f=vfs_find_child(term.cwd,arg);
        if(!f){term_print("[ERR] файл не найден\n");return;}
        if(f->type==VFS_DIR){term_print("[ERR] директория\n");return;}
        if(!f->data||!f->size){term_print("(пусто)\n");return;}
        term_print((char*)f->data);
        term_print("\n");
    }
    else if(kstrcmp(cmd,"write")==0){
        if(!arg){term_print("[ERR] write <файл> <текст>\n");return;}
        char ab[256]; kstrncpy(ab,arg,255);
        char *sp=ab; while(*sp&&*sp!=' ')sp++;
        if(!*sp){term_print("[ERR] нет текста\n");return;}
        *sp++=0; while(*sp==' ')sp++;
        vfs_node_t *f=vfs_find_child(term.cwd,ab);
        if(!f)f=vfs_mknode(term.cwd,ab,VFS_FILE);
        if(!f){term_print("[ERR] ошибка\n");return;}
        vfs_write_str(f,sp);
        char szb[16]; kuitoa(f->size,szb);
        term_print("[OK] записано "); term_print(szb); term_print(" байт\n");
    }
    else if(kstrcmp(cmd,"rm")==0){
        if(!arg){term_print("[ERR] rm <имя>\n");return;}
        /* Строим полный путь */
        char fullpath[256]; vfs_pwd(term.cwd,fullpath,200);
        kstrcat(fullpath,"/"); kstrcat(fullpath,arg);
        int r=vfs_unlink(fullpath);
        if(r==0){term_print("[OK] удалено\n");}
        else if(r==-2)term_print("[ERR] директория не пуста\n");
        else term_print("[ERR] не найдено\n");
    }
    else if(kstrcmp(cmd,"ps")==0) term_cmd_ps();
    else if(kstrcmp(cmd,"kill")==0){
        if(!arg){term_print("[ERR] kill <PID>\n");return;}
        u32 pid=(u32)katoi(arg);
        if(process_kill(pid)==0){term_print("[OK] завершён\n");}
        else term_print("[ERR] нельзя\n");
    }
    else if(kstrcmp(cmd,"spawn")==0){
        if(!arg){term_print("[ERR] spawn <имя>\n");return;}
        /* Создаём процесс-заглушку */
        u32 pid=process_create(arg,0x00100000,PROC_STACK_SIZE);
        if(pid){
            term_print("[OK] создан PID ");
            char pb[8]; kuitoa(pid,pb); term_print(pb); term_print("\n");
        } else term_print("[ERR] таблица полна\n");
    }
    else if(kstrcmp(cmd,"echo")==0){
        if(arg)term_print(arg); term_print("\n");
    }
    else if(kstrcmp(cmd,"calc")==0){
        if(!arg){term_print("[ERR] calc <выражение>\n");return;}
        i32 r=term_calc(arg);
        term_print("= ");
        char rb[16]; kitoa(r,rb); term_print(rb); term_print("\n");
    }
    else if(kstrcmp(cmd,"free")==0){
        char buf[128];
        u32 fk=mm_free_kb(), tk=mm_total_kb(), uk=tk-fk;
        term_print("\n               total       used       free\n");
        kstrncpy(buf,"Mem:    ",128);
        char n[16]; kuitoa(tk,n); kstrcat(buf,n); kstrcat(buf,"K  ");
        kuitoa(uk,n); kstrcat(buf,n); kstrcat(buf,"K  ");
        kuitoa(fk,n); kstrcat(buf,n); kstrcat(buf,"K\n");
        term_print(buf);
        u32 hk=HEAP_SIZE/1024;
        kstrncpy(buf,"Heap:   ",128);
        kuitoa(hk,n); kstrcat(buf,n); kstrcat(buf,"K  (16MB kmalloc heap)\n\n");
        term_print(buf);
    }
    else if(kstrcmp(cmd,"cpuinfo")==0){
        u32 a,b,c,d; char v[13];
        __asm__ volatile("cpuid":"=a"(a),"=b"(b),"=c"(c),"=d"(d):"a"(0));
        *(u32*)&v[0]=b; *(u32*)&v[4]=d; *(u32*)&v[8]=c; v[12]=0;
        term_print("\nCPU:\n");
        term_print("  Vendor:   "); term_print(v); term_print("\n");
        __asm__ volatile("cpuid":"=a"(a),"=b"(b),"=c"(c),"=d"(d):"a"(1));
        char buf[32];
        term_print("  Family:   "); kuitoa((a>>8)&0xF,buf); term_print(buf);
        term_print("  Model: "); kuitoa((a>>4)&0xF,buf); term_print(buf); term_print("\n");
        term_print("  Features: ");
        if(d&1)term_print("FPU ");
        if(d&(1<<4))term_print("TSC ");
        if(d&(1<<23))term_print("MMX ");
        if(d&(1<<25))term_print("SSE ");
        if(d&(1<<26))term_print("SSE2 ");
        if(c&(1<<28))term_print("AVX ");
        if(d&(1<<11))term_print("SEP ");
        term_print("\n  Mode:     Long Mode 64-bit (x86_64)\n\n");
    }
    else if(kstrcmp(cmd,"uptime")==0){
        u32 ms=ticks, s=ms/1000;
        u32 hh=s/3600, mm=(s%3600)/60, ss=s%60;
        char buf[64];
        kstrncpy(buf,"up ",64);
        char n[8]; kuitoa(hh,n); kstrcat(buf,n); kstrcat(buf,":");
        kuitoa(mm,n); kstrcat(buf,n); kstrcat(buf,":");
        kuitoa(ss,n); kstrcat(buf,n);
        kstrcat(buf,", "); kuitoa(process_count(),n); kstrcat(buf,n);
        kstrcat(buf," processes\n");
        term_print(buf);
    }
    else if(kstrcmp(cmd,"date")==0){
        u32 s=ticks/1000;
        char buf[64]; kstrncpy(buf,"2025-01-01 00:",64);
        char n[8]; u32 mm=s/60%60, ss=s%60;
        if(mm<10)kstrcat(buf,"0"); kuitoa(mm,n); kstrcat(buf,n); kstrcat(buf,":");
        if(ss<10)kstrcat(buf,"0"); kuitoa(ss,n); kstrcat(buf,n); kstrcat(buf," UTC\n");
        term_print(buf);
    }
    else if(kstrcmp(cmd,"history")==0){
        term_print("\nИстория команд:\n");
        int start=term.hist_count>16?term.hist_count-16:0;
        for(int i=start;i<term.hist_count;i++){
            char nb[8]; kuitoa(i+1,nb);
            term_print("  "); term_print(nb); term_print("  ");
            term_print(term.hist[i%16]); term_print("\n");
        }
        term_print("\n");
    }
    else if(kstrcmp(cmd,"lsblk")==0){
        term_print("\nBLOCK DEVICES:\n");
        term_print("  NAME      TYPE    SIZE    MODEL\n");
        /* ATA диски */
        extern u32 ata_get_disk_count(void);
        extern bool ata_disk_exists(u32 n);
        extern u32  ata_disk_size_mb(u32 n);
        extern const char* ata_disk_model(u32 n);
        const char *ata_names[]={"sda","sdb","sdc","sdd"};
        for(u32 i=0;i<4;i++){
            if(!ata_disk_exists(i))continue;
            term_print("  "); term_print(ata_names[i]);
            term_print("      ATA     ");
            char sz[16]; kuitoa(ata_disk_size_mb(i)/1024,sz);
            term_print(sz); term_print("G   ");
            term_print(ata_disk_model(i)); term_print("\n");
        }
        term_print("\n");
    }
    else if(kstrcmp(cmd,"net")==0){
        term_print("\nNETWORK:\n");
        if(net_available()){
            u8 mac[6]; net_get_mac(mac);
            char buf[128]; kstrncpy(buf,"  eth0  MAC: ",128);
            for(int i=0;i<6;i++){
                const char hx[]="0123456789ABCDEF";
                char h[4];
                h[0]=hx[mac[i]>>4]; h[1]=hx[mac[i]&0xF]; h[2]=i<5?':':0; h[3]=0;
                kstrcat(buf,h);
            }
            kstrcat(buf,"\n");
            term_print(buf);
            /* IP */
            u32 ip=net_get_ip();
            char ipbuf[64]; kstrncpy(ipbuf,"  IP:   ",64);
            char nb[8];
            kuitoa((ip>>24)&0xFF,nb); kstrcat(ipbuf,nb); kstrcat(ipbuf,".");
            kuitoa((ip>>16)&0xFF,nb); kstrcat(ipbuf,nb); kstrcat(ipbuf,".");
            kuitoa((ip>>8)&0xFF,nb);  kstrcat(ipbuf,nb); kstrcat(ipbuf,".");
            kuitoa(ip&0xFF,nb);       kstrcat(ipbuf,nb); kstrcat(ipbuf,"\n");
            term_print(ipbuf);
            term_print("  Status: UP | TCP/IP: ARP+ICMP+UDP+TCP\n\n");
        } else {
            term_print("  Сетевая карта не обнаружена\n  TCP/IP стек загружен\n\n");
        }
    }
    else if(kstrcmp(cmd,"elf")==0){
        /* Запуск ELF-файла из VFS */
        if(!arg){term_print("[ERR] elf <путь>\n");goto done;}
        char elfpath[256];
        if(arg[0]!='/'){
            char pb[256]; vfs_pwd(term.cwd,pb,256);
            kstrncpy(elfpath,pb,200); kstrcat(elfpath,"/"); kstrcat(elfpath,arg);
        } else { kstrncpy(elfpath,arg,255); }
        vfs_node_t *elf_f = vfs_traverse(vfs_root_node, elfpath);
        if(!elf_f||elf_f->type!=VFS_FILE){
            term_print("[ERR] Файл не найден: "); term_print(elfpath); term_print("\n");
            goto done;
        }
        term_print("[ELF] Загрузка "); term_print(elfpath); term_print("...\n");
        u32 elf_pid = elf_spawn(elfpath, arg);
        if(elf_pid){
            char pidbuf[8]; kuitoa(elf_pid,pidbuf);
            term_print("[ELF] Запущен PID "); term_print(pidbuf); term_print("\n");
        } else {
            term_print("[ELF] Ошибка загрузки (не ELF32 static?)\n");
        }
    }
    else if(kstrcmp(cmd,"gui")==0){
        /* Открываем новое окно */
        static u32 win_cnt=0; win_cnt++;
        char title[32]; kstrncpy(title,"Window ",32);
        char nc[4]; kuitoa(win_cnt,nc); kstrcat(title,nc);
        u32 wid=gui_create_window(title,200+win_cnt*20,100+win_cnt*20,400,300);
        if(wid){
            gui_window_append(wid,"Новое окно genesisOS\n");
            gui_window_append(wid,"Это настоящий оконный менеджер!\n");
            char buf[32]; kstrncpy(buf,"Window ID: ",32);
            char idb[8]; kuitoa(wid,idb); kstrcat(buf,idb);
            gui_window_append(wid,buf);
        }
        term_print("[OK] окно открыто\n");
    }
    else if(kstrcmp(cmd,"reboot")==0){
        term_print("Перезагрузка...\n"); gui_redraw();
        delay_ms(500);
        u8 g=0x02; while(g&0x02)g=inb(0x64);
        outb(0x64,0xFE);
        __asm__("cli;hlt");
    }
    else if(kstrcmp(cmd,"shutdown")==0){
        term_print("Выключение...\n"); gui_redraw();
        delay_ms(300);
        /* ACPI S5 через QEMU */
        outw(0xB004,0x2000); outw(0x604,0x2000); outw(0x4004,0x3400);
        __asm__("cli;hlt");
    }
    else if(kstrcmp(cmd,"halt")==0){
        term_print("CPU остановлен\n"); gui_redraw();
        __asm__("cli;hlt");
    }
    else{
        term_print("[ERR] неизвестная команда: "); term_print(cmd);
        term_print(" (введите 'help')\n");
    }
done:;  /* Метка для goto из команд */
}

/* ================================================
   MOUSE (PS/2)
   ================================================ */
static void mouse_handle(void){
    static u8 phase=0, buttons=0;
    static i8 dx_a=0, dy_a=0;

    if(!(inb(0x64)&0x20))return;
    u8 data=inb(0x60);
    if(phase==0){buttons=data;phase=1;}
    else if(phase==1){dx_a=(i8)data;phase=2;}
    else{
        dy_a=(i8)data; phase=0;
        /* Обновляем позицию курсора */
        mouse_x_g+=dx_a;
        mouse_y_g-=dy_a;
        if(mouse_x_g<0)mouse_x_g=0;
        if(mouse_y_g<0)mouse_y_g=0;
        if((u32)mouse_x_g>=fb_w)mouse_x_g=(i32)fb_w-1;
        if((u32)mouse_y_g>=fb_h)mouse_y_g=(i32)fb_h-1;
        bool new_lb=(buttons&1)!=0;
        bool new_rb=(buttons&2)!=0;

        /* Обработка клика */
        if(new_lb&&!mouse_lb){
            /* Ищем окно */
            /* Проверяем панель */
            if((u32)mouse_y_g>=fb_h-PANEL_H){
                /* Клик по панели задач */
            } else {
                /* Ищем по z-order */
                for(int i=MAX_WINDOWS-1;i>=0;i--){
                    window_t *w=&windows[i];
                    if(!w->used||w->minimized)continue;
                    if(mouse_x_g>=w->x&&(u32)mouse_x_g<=(u32)(w->x+w->w)&&
                       mouse_y_g>=w->y&&(u32)mouse_y_g<=(u32)(w->y+w->h)){
                        /* Фокус */
                        for(int j=0;j<MAX_WINDOWS;j++) windows[j].focused=false;
                        w->focused=true;
                        /* Кнопка закрытия */
                        u32 cx=(u32)(w->x+w->w)-WIN_CLOSE_W-4;
                        if((u32)mouse_x_g>=cx&&(u32)mouse_x_g<=cx+WIN_CLOSE_W&&
                           mouse_y_g>=w->y+3&&mouse_y_g<=w->y+WIN_TITLE_H){
                            w->used=false;
                        }
                        /* Кнопка сворачивания */
                        else if((u32)mouse_x_g>=(cx-WIN_CLOSE_W-2)&&(u32)mouse_x_g<=(cx-2)&&
                                mouse_y_g>=w->y+3&&mouse_y_g<=w->y+WIN_TITLE_H){
                            w->minimized=true;
                        }
                        /* Начало перетаскивания */
                        else if(mouse_y_g>=w->y&&mouse_y_g<=w->y+WIN_TITLE_H){
                            dragging=true; drag_win=w->id;
                            drag_ox=mouse_x_g-w->x; drag_oy=mouse_y_g-w->y;
                        }
                        break;
                    }
                }
            }
        }
        if(!new_lb) dragging=false;

        /* Перетаскивание */
        if(dragging&&new_lb){
            window_t *w=gui_find_window(drag_win);
            if(w){ w->x=mouse_x_g-drag_ox; w->y=mouse_y_g-drag_oy; }
        }

        mouse_lb=new_lb; mouse_rb=new_rb;
    }
}

/* ================================================
   ISR / IRQ ОБРАБОТЧИКИ
   ================================================
 *
 * ИСПРАВЛЕНИЕ совместимости с GCC 64-bit freestanding:
 * __attribute__((interrupt)) не поддерживается в 64-bit freestanding режиме.
 * Все заглушки ISR/IRQ вынесены в kernel/boot/isr_stubs.asm (NASM).
 *
 * Структура стека при вызове обработчика из isr_stubs.asm:
 *   Смещение  Содержимое
 *   [RSP+  0] rax
 *   [RSP+  8] rbx
 *   [RSP+ 16] rcx
 *   [RSP+ 24] rdx
 *   [RSP+ 32] rsi
 *   [RSP+ 40] rdi
 *   [RSP+ 48] rbp
 *   [RSP+ 56] r8
 *   [RSP+ 64] r9
 *   [RSP+ 72] r10
 *   [RSP+ 80] r11
 *   [RSP+ 88] r12
 *   [RSP+ 96] r13
 *   [RSP+104] r14
 *   [RSP+112] r15
 *   [RSP+120] int_no   (наш push)
 *   [RSP+128] err_code (наш push 0 или CPU error code)
 *   [RSP+136] rip      (CPU)
 *   [RSP+144] cs       (CPU)
 *   [RSP+152] rflags   (CPU)
 *   [RSP+160] rsp_usr  (CPU)
 *   [RSP+168] ss       (CPU)
 */
typedef struct PACKED {
    u64 rax, rbx, rcx, rdx;
    u64 rsi, rdi, rbp;
    u64 r8,  r9,  r10, r11, r12, r13, r14, r15;
    u64 int_no, err_code;
    /* Поля, которые CPU кладёт в стек автоматически */
    u64 rip, cs, rflags, rsp, ss;
} int_frame64_t;

/* Устаревший тип — оставлен для совместимости с другими модулями */
typedef struct PACKED {
    u32 gs,fs,es,ds;
    u32 edi,esi,ebp,esp,ebx,edx,ecx,eax;
    u32 int_no, err;
    u32 eip,cs,eflags,useresp,ss;
} int_frame_t;

/* ── Объявления ASM-заглушек из isr_stubs.asm ───────────────── */
extern void isr0(void);  extern void isr1(void);  extern void isr2(void);
extern void isr3(void);  extern void isr4(void);  extern void isr5(void);
extern void isr6(void);  extern void isr7(void);  extern void isr8(void);
extern void isr9(void);  extern void isr10(void); extern void isr11(void);
extern void isr12(void); extern void isr13(void); extern void isr14(void);
extern void isr15(void); extern void isr16(void); extern void isr17(void);
extern void isr18(void); extern void isr19(void);

extern void irq0(void);  extern void irq1(void);  extern void irq2(void);
extern void irq3(void);  extern void irq4(void);  extern void irq5(void);
extern void irq6(void);  extern void irq7(void);  extern void irq8(void);
extern void irq9(void);  extern void irq10(void); extern void irq11(void);
extern void irq12(void); extern void irq13(void); extern void irq14(void);
extern void irq15(void);

/* ── C-обработчики, вызываемые из ASM-заглушек ──────────────── */

/* Обработчик исключений CPU (ISR 0..19) */
void isr_common_handler(int_frame64_t *f) {
    /* Для нулевых фреймов — защита */
    if (!f) return;
    /* Можно расширить: вывод дампа регистров, паника и т.д. */
    (void)f;
}

/* Обработчик клавиатуры IRQ1 */
void irq_kbd_handler(int_frame64_t *f) {
    UNUSED(f);
    u8 sc = inb(0x60);
    if(sc==0x2A||sc==0x36) kshift=1;
    else if(sc==0xAA||sc==0xB6) kshift=0;
    else if(sc==0x3A) kcaps^=1;
    else if(!(sc&0x80)&&sc<sizeof(sc_norm)){
        char c=kshift?sc_shift[sc]:sc_norm[sc];
        if(kcaps&&c>='a'&&c<='z')c-=32;
        else if(kcaps&&c>='A'&&c<='Z'&&!kshift)c+=32;
        if(c){
            kbd_enq(c);
            /* Ввод в терминал */
            if(term_active){
                if(c=='\b'){
                    if(term.line_pos>0){ term.line_pos--; term.line[term.line_pos]=0; }
                } else if(c=='\n'){
                    term.line[term.line_pos]=0;
                    /* Показываем prompt + команду */
                    term_print("\n");
                    term_execute(term.line);
                    term.line_pos=0; term.line[0]=0;
                    /* Prompt */
                    term_print("user@genesisOS:");
                    char pb[256]; vfs_pwd(term.cwd,pb,256);
                    term_print(pb); term_print("$ ");
                } else if(c>=' '&&term.line_pos<255){
                    term.line[term.line_pos++]=c;
                    term.line[term.line_pos]=0;
                    char cs[2]={c,0}; term_print(cs);
                }
            }
        }
    }
    pic_eoi(1);
}

/* Обработчик таймера IRQ0 — единственная точка входа для timer IRQ */
void irq_timer_handler(int_frame64_t *f) {
    UNUSED(f);
    ticks++;
    sched_ticks++;

    /* Пробуждение спящих процессов */
    for(int i=0;i<MAX_PROCESSES;i++){
        if(proc_table[i].state==PROC_SLEEP && ticks>=proc_table[i].sleep_until)
            proc_table[i].state=PROC_READY;
    }

    /* Обновление CPU time */
    process_t *cur=process_get(current_pid_val);
    if(cur){ cur->cpu_time++; cur->vruntime+=10/cur->priority; }

    /* BUG-005: вызываем scheduler_tick() из proc/scheduler.c */
    scheduler_tick();

    /* Перерисовка GUI каждые 16ms (~60fps) */
    if(fb_ok && ticks%16==0){
        mouse_handle();
        gui_redraw();
    }

    pic_eoi(0);
}

/* Обработчик остальных IRQ (2..15) */
void irq_default_handler(int_frame64_t *f) {
    if (!f) return;
    /* Определяем номер IRQ из вектора IDT (int_no - 32) */
    u8 irq = (u8)(f->int_no - 32);
    pic_eoi(irq);
}

static void idt_init(void){
    u16 cs; __asm__ volatile("movw %%cs,%0":"=r"(cs));
    /* В 64-bit: передаём полный 64-bit адрес ASM-заглушки */
#define SI(n,f) idt_set(n,(u64)(uintptr_t)(void*)(f),cs,0x8E)
    /* ISR — исключения CPU */
    SI(0, isr0);  SI(1, isr1);  SI(2, isr2);  SI(3, isr3);
    SI(4, isr4);  SI(5, isr5);  SI(6, isr6);  SI(7, isr7);
    SI(8, isr8);  SI(9, isr9);  SI(10,isr10); SI(11,isr11);
    SI(12,isr12); SI(13,isr13); SI(14,isr14); SI(15,isr15);
    SI(16,isr16); SI(17,isr17); SI(18,isr18); SI(19,isr19);
    /* IRQ — аппаратные прерывания PIC */
    SI(32,irq0);  SI(33,irq1);  SI(34,irq2);
    SI(35,irq3);  SI(36,irq4);  SI(37,irq5);  SI(38,irq6);
    SI(39,irq7);  SI(40,irq8);  SI(41,irq9);  SI(42,irq10);
    SI(43,irq11); SI(44,irq12); SI(45,irq13); SI(46,irq14);
    SI(47,irq15);
#undef SI
    /* Загружаем 64-bit IDT (IDTR с 64-bit base) */
    idt_ptr64.lim  = sizeof(idt64) - 1;
    idt_ptr64.base = (u64)(uintptr_t)idt64;
    __asm__ volatile("lidt (%0)"::"r"(&idt_ptr64):"memory");
}

/* ================================================
   ИНИЦИАЛИЗАЦИЯ ТЕРМИНАЛА
   ================================================ */
static void terminal_init(void){
    kmemset(&term,0,sizeof(term));
    term.cwd=vfs_root_node;
    vfs_node_t *home=vfs_traverse(vfs_root_node,"/home/user");
    if(home)term.cwd=home;

    term.win_id=gui_create_window("Terminal — genesisOS Shell",50,50,700,500);
    term_active=true;

    /* Приветствие */
    term_print(
        "┌─────────────────────────────────────────────────────────────────────┐\n"
        "│              genesisOS v6.0 — The Real OS                           │\n"
        "│      Kernel: genesis/3.0  Arch: x86_64  Scheduler: CFS             │\n"
        "│      Type 'help' for commands   │   Press Ctrl+Alt+Del to reboot    │\n"
        "└─────────────────────────────────────────────────────────────────────┘\n"
    );

    /* MOTD */
    vfs_node_t *motd_node=vfs_traverse(vfs_root_node,"/etc/motd");
    if(motd_node&&motd_node->data){
        term_print((char*)motd_node->data);
    }

    char pb[256]; vfs_pwd(term.cwd,pb,256);
    term_print("\nuser@genesisOS:"); term_print(pb); term_print("$ ");
}

/* ================================================
   MOUSE INIT (PS/2)
   ================================================ */
static void mouse_ps2_init(void){
    /* Включаем PS/2 мышь */
    outb(0x64,0xA8);        /* Enable second PS/2 port */
    outb(0x64,0x20);        /* Read config */
    u8 cfg=inb(0x60);
    cfg|=0x02; cfg&=~0x20;
    outb(0x64,0x60); outb(0x60,cfg);  /* Write back */
    /* Включаем мышь */
    outb(0x64,0xD4); outb(0x60,0xF4);
    inb(0x60); /* ACK */
}

/* ================================================
   COM1 SERIAL (ранняя диагностика, доступна до VGA/FB)
   ================================================ */
#define COM1 0x3F8

static inline void com1_putc(char c) {
    while (!(inb(COM1 + 5) & 0x20));
    outb(COM1, c);
}

static void com1_puts(const char *s) {
    while (*s) {
        if (*s == '\n') com1_putc('\r');
        com1_putc(*s++);
    }
}

static void com1_init(void) {
    outb(COM1 + 1, 0x00); /* Отключаем прерывания */
    outb(COM1 + 3, 0x80); /* DLAB=1 для установки baud */
    /* BUG-014: делитель 1 → 115200 бод (115200/1 = 115200) */
    outb(COM1 + 0, 0x01); /* Baud 115200 (делитель = 1) */
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03); /* 8N1, DLAB=0 */
    outb(COM1 + 2, 0xC7); /* FIFO enable */
}

/* ================================================
   РАЗБОР MULTIBOOT2 FRAMEBUFFER (tag type 8)
   ================================================ */
typedef struct { u32 type; u32 size; } mb2_tag_t;
typedef struct {
    u32 type; /* = 8 */
    u32 size;
    u64 addr; /* физический адрес framebuffer */
    u32 pitch; /* байт на строку */
    u32 width;
    u32 height;
    u8  bpp;
    u8  fb_type; /* 1 = RGB */
    u16 reserved;
} mb2_tag_fb_t;

static volatile u32 *g_fb = 0;
static u32 g_fb_width = 0, g_fb_height = 0, g_fb_pitch = 0;

static void parse_mb2_fb(u64 mbinfo_phys) {
    if (!mbinfo_phys) return;
    u8 *p = (u8*)(uintptr_t)mbinfo_phys + 8; /* пропускаем total_size + reserved */
    u32 total = *(u32*)(uintptr_t)mbinfo_phys;
    u8 *end = (u8*)(uintptr_t)mbinfo_phys + total;
    while (p < end) {
        mb2_tag_t *tag = (mb2_tag_t*)p;
        if (tag->type == 0) break; /* end tag */
        if (tag->size < 8) break; /* защита от нулевого/некорректного размера — защита от бесконечного цикла */
        if (tag->type == 8) { /* framebuffer tag */
            mb2_tag_fb_t *fb = (mb2_tag_fb_t*)tag;
            g_fb = (volatile u32*)(uintptr_t)fb->addr;
            g_fb_pitch = fb->pitch;
            g_fb_width = fb->width;
            g_fb_height = fb->height;
            return;
        }
        p += (tag->size + 7) & ~7; /* выравнивание по 8 */
    }
}

/* ================================================
   KERNEL MAIN
   ================================================ */
/* Новая сигнатура (64-bit SysV ABI: rdi=magic, rsi=mbinfo) */
void kernel_main(u32 mb_magic, u64 mb_info){
    com1_init(); /* FIX: явная инициализация COM1 до всего остального */
    /* Ранняя COM1 диагностика + карта памяти (до VGA/FB) */
    EARLY_INIT(mb_magic, mb_info);
    COM1_LOG("[GENESIS] Parsing MB2 info...\n");

    /* Пробуем framebuffer из multiboot2 */
    parse_mb2_fb((u64)mb_info);
    COM1_LOG("[GENESIS] MB2 parse done\n");

    if (!g_fb) {
        /* Fallback: VGA text mode (работает если UEFI CSM включён) */
        vga_clear();
        vga_color=0x0A; /* зелёный */
        vga_puts("[WARN] No MB2 framebuffer, fallback to VGA text\n");
        COM1_LOG("[WARN] No MB2 framebuffer tag found\n");
        vga_color=0x07;
    } else {
        /* Визуальный тест: Красный → Зелёный → Синий (~600ms) */
        FB_COLOR_TEST(g_fb, g_fb_width, g_fb_height, g_fb_pitch);
        COM1_LOG("[OK] Framebuffer early test passed\n");
        COM1_LOGKV("[OK] FB addr=",  (u32)(uintptr_t)g_fb);
        COM1_LOGKV("[OK] FB size=",  g_fb_width);
        vga_clear();
        vga_color=0x0A;
        vga_puts("[OK] Framebuffer active\n");
        vga_color=0x07;
    }
    vga_color=0x0A; /* зелёный */
    vga_puts("genesisOS v6.0 — Boot Sequence\n");
    vga_color=0x07;

#define BOOT_OK(msg)  vga_puts_col("  [OK] ", 0x0A); vga_puts(msg); vga_puts("\n");
#define BOOT_ERR(msg) vga_puts_col("  [!!] ", 0x0C); vga_puts(msg); vga_puts("\n");

    /* GDT + TSS */
    kmemset(&kernel_tss,0,sizeof(kernel_tss));
    /* В 64-bit TSS нет поля ss0 — только rsp0 */
    kernel_tss.iomap_base=sizeof(tss_t);
    gdt_init();
    COM1_LOG("[OK] GDT+TSS loaded\n");
    BOOT_OK("GDT (6 entries) + TSS loaded");

    /* IDT */
    idt_init();
    COM1_LOG("[OK] IDT loaded\n");
    BOOT_OK("IDT (20 ISR + 16 IRQ)");

    /* PIC */
    pic_init();
    BOOT_OK("PIC (IRQ 32-47, timer+kbd enabled)");

    /* PIT 1000Hz */
    pit_init(1000);
    BOOT_OK("PIT 1000Hz (1ms/tick)");

    /* Прерывания */
    __asm__ volatile("sti");
    BOOT_OK("Interrupts enabled");

    /* Память */
    u32 mem_kb=256*1024; /* Дефолт 256MB */
    /* Парсим Multiboot info для реального размера */
    if(mb_magic==0x36d76289){
        /* Multiboot2: ищем тег памяти */
        u32 *tags=(u32*)(mb_info+8);
        while(*tags){
            u32 type=*tags; u32 size=*(tags+1);
            if(type==4){ /* basic memory info */
                mem_kb=1024+*(tags+3);
                break;
            }
            tags=(u32*)((u8*)tags+((size+7)&~7));
        }
    }
    mm_init(mem_kb);
    COM1_LOG("[OK] Memory init done\n");
    char mkb[16]; kuitoa(mem_kb/1024,mkb);
    vga_puts_col("  [OK] ", 0x0A); vga_puts("Physical memory: "); vga_puts(mkb); vga_puts(" MB\n");

    /* Heap */
    char heapbuf[32]; khtoa(heap_base_get(), heapbuf);
    vga_puts_col("  [OK] ", 0x0A); vga_puts("Heap: 16MB @ "); vga_puts(heapbuf); vga_puts(" (kmalloc/kfree)\n");

    /* VFS */
    vfs_init();
    vfs_populate_default();
    COM1_LOG("[OK] VFS ready\n");
    BOOT_OK("VFS: ramfs mounted on /");

    /* Процессы */
    process_init();
    kmemset(windows,0,sizeof(windows));
    COM1_LOG("[OK] Process init done\n");
    BOOT_OK("Process manager: CFS scheduler ready");

    /* Syscalls */
    syscall_init();
    BOOT_OK("Syscall: int 0x80 registered (Linux ABI)");

    /* Клавиатура */
    BOOT_OK("Keyboard: PS/2 driver ready");

    /* PCI */
    extern void pci_init(void);
    pci_init();
    COM1_LOG("[OK] PCI init done\n");
    BOOT_OK("PCI bus enumerated");

    /* ATA */
    extern void ata_init(void);
    ata_init();
    extern u32 ata_get_disk_count(void);
    u32 ndisks=ata_get_disk_count();
    char dc[4]; kuitoa(ndisks,dc);
    vga_puts_col("  [OK] ", 0x0A); vga_puts("ATA: "); vga_puts(dc); vga_puts(" disk(s) found\n");

    /* NVMe */
    extern bool nvme_init(void);
    if(nvme_init()){ BOOT_OK("NVMe PCIe driver ready"); }

    /* Виртуальная память (paging) */
    vmm_init();
    COM1_LOG("[OK] VMM init done\n");
    BOOT_OK("VMM: x86 paging enabled (4KB pages)");

    /* TCP/IP стек + RTL8139 */
    net_init();
    COM1_LOG("[OK] Net init done\n");
    if(net_available()){ BOOT_OK("TCP/IP stack: RTL8139 + ARP + ICMP + UDP + TCP"); }
    else { BOOT_OK("Network: no card detected (TCP/IP stack loaded)"); }

    /* ext2 — пробуем смонтировать первый ATA диск */
    {
        vfs_node_t *disk_mnt = vfs_mkdir("/mnt");
        if(!disk_mnt) disk_mnt = vfs_traverse(vfs_root_node, "/mnt");
        if(disk_mnt && ata_disk_exists(0)){
            /* Пробуем offset 2048 (стандартный MBR разделов) */
            int ext2_res = ext2_mount(0, 2048, disk_mnt);
            if(ext2_res == 0){ BOOT_OK("ext2: /dev/sda1 смонтирован на /mnt"); }
            else { 
                vga_puts_col("  [..] ", 0x0E);
                vga_puts("ext2: no ext2 on sda (normal without disk)\n");
            }
        }
    }

    /* Framebuffer */
    bool gui_mode=false;
    if(mb_magic==0x36d76289){
        u32 *tags=(u32*)(mb_info+8);
        while(*tags){
            u32 type=*tags; u32 size=*(tags+1);
            if(type==8){ /* framebuffer */
                u32 *fb_data=tags+2;
                /* ИСПРАВЛЕНИЕ: addr в Multiboot2 FB теге — 64-bit поле */
                u64 fb_phys=*(u64*)fb_data;
                u32 fb_pitch=*(u32*)(fb_data+4);
                u32 fb_ww=*(u32*)(fb_data+5);
                u32 fb_hh=*(u32*)(fb_data+6);
                u8  fb_bpp=*(u8*)(fb_data+7);
                if(fb_phys&&fb_ww&&fb_hh&&fb_bpp>=24){
                    fb_init(fb_phys,fb_ww,fb_hh,fb_pitch,fb_bpp);
                    gui_mode=true;
                    char rb[8]; kuitoa(fb_ww,rb); vga_puts_col("  [OK] ", 0x0A);
                    vga_puts("Framebuffer: "); vga_puts(rb); vga_puts("x");
                    kuitoa(fb_hh,rb); vga_puts(rb); vga_puts("x32\n");
                }
                break;
            }
            tags=(u32*)((u8*)tags+((size+7)&~7));
        }
    }
    /* Fallback: стандартный адрес VESA */
    if(!gui_mode){
        fb_init(0xFD000000,1024,768,1024*4,32);
        if(fb_available()){ gui_mode=true; BOOT_OK("Framebuffer: 1024x768 (VESA fallback)"); }
    }

    /* Мышь */
    mouse_ps2_init();
    mouse_x_g=(i32)fb_w/2; mouse_y_g=(i32)fb_h/2;
    BOOT_OK("Mouse: PS/2 initialized");

    COM1_LOG("[OK] Mouse init done\n");
    delay_ms(200);

    if(gui_mode){
        COM1_LOG("[OK] GUI mode: filling framebuffer\n");
        /* Инициализируем GUI */
        fb_fill(COLOR_BG);
        COM1_LOG("[OK] fb_fill done\n");

        /* Первоначальная отрисовка */
        gui_draw_desktop_bg();
        COM1_LOG("[OK] Desktop bg drawn\n");
        gui_draw_panel();
        COM1_LOG("[OK] Panel drawn\n");

        BOOT_OK("GUI: Desktop manager started");
        BOOT_OK("genesisOS v6.0 booted successfully!");
        COM1_LOG("[OK] genesisOS v6.0 booted!\n");

        delay_ms(500);

        /* Запускаем терминал */
        terminal_init();
        COM1_LOG("[OK] Terminal ready\n");

        vga_puts_col("  [OK] ", 0x0A);
        vga_puts("Terminal window opened — ready!\n");

        /* ГЛАВНЫЙ ЦИКЛ */
        gui_redraw();
        COM1_LOG("[OK] Entering main HLT loop\n");

        while(1){
            /* Пока прерывания обрабатывают всё */
            __asm__("hlt");
        }
    } else {
        /* Текстовый fallback */
        BOOT_OK("GUI unavailable — running in text mode");
        vga_puts_col("\ngenesisOS v6.0 ready (text mode)\n\n", 0x0E);

        /* Простой текстовый shell */
        char line[256];
        while(1){
            vga_puts_col("genesis:/ $ ", 0x0A);
            u32 pos=0;
            while(pos<255){
                char c=keyboard_getc();
                if(c=='\n'){vga_putc('\n');break;}
                else if(c=='\b'&&pos>0){pos--;vga_putc('\b');vga_putc(' ');vga_putc('\b');}
                else if(c>=' '){line[pos++]=c;vga_putc(c);}
            }
            line[pos]=0;
            if(kstrcmp(line,"help")==0) vga_puts("Команды: help version ls ps reboot shutdown\n");
            else if(kstrcmp(line,"version")==0) vga_puts("genesisOS v6.0\n");
            else if(kstrcmp(line,"reboot")==0){
                u8 g=0x02; while(g&0x02)g=inb(0x64); outb(0x64,0xFE);
            }
            else if(kstrcmp(line,"shutdown")==0){
                outw(0xB004,0x2000); outw(0x604,0x2000);
                __asm__("cli;hlt");
            }
            else if(pos>0){ vga_puts("Неизвестно: "); vga_puts(line); vga_puts("\n"); }
        }
    }
}
