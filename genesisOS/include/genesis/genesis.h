/*
 * genesisOS — genesis.h
 * Единый заголовочный файл ядра: типы, структуры, константы
 * Подключается во все модули вместо дублирующих локальных typedef'ов
 * Лицензия: MIT
 */

#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* ============================================================
   БАЗОВЫЕ ТИПЫ
   ============================================================ */
typedef uint8_t   u8;
typedef uint16_t  u16;
typedef uint32_t  u32;
typedef uint64_t  u64;
typedef int8_t    i8;
typedef int16_t   i16;
typedef int32_t   i32;
typedef int64_t   i64;
typedef int32_t   s32;
typedef int16_t   s16;
typedef int8_t    s8;

/* ============================================================
   ВСПОМОГАТЕЛЬНЫЕ МАКРОСЫ
   ============================================================ */
#define PACKED    __attribute__((packed))
#define ALIGNED(n) __attribute__((aligned(n)))
#define UNUSED(x) ((void)(x))

/* ============================================================
   PORT I/O (инлайн-функции без libc)
   ============================================================ */
static inline void outb(u16 port, u8 val) {
    __asm__ volatile("outb %0, %1" :: "a"(val), "Nd"(port));
}
static inline u8 inb(u16 port) {
    u8 val;
    __asm__ volatile("inb %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}
static inline void outw(u16 port, u16 val) {
    __asm__ volatile("outw %0, %1" :: "a"(val), "Nd"(port));
}
static inline u16 inw(u16 port) {
    u16 val;
    __asm__ volatile("inw %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}
static inline void outl(u16 port, u32 val) {
    __asm__ volatile("outl %0, %1" :: "a"(val), "Nd"(port));
}
static inline u32 inl(u16 port) {
    u32 val;
    __asm__ volatile("inl %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

/* Короткая задержка для I/O (запись в порт 0x80 — POST диагностика) */
static inline void io_wait(void) {
    __asm__ volatile("outb %%al, $0x80" :: "a"((u8)0));
}

/* Сетевой порядок байт (big-endian) ↔ little-endian */
static inline u16 ntohs(u16 x) { return (u16)((x >> 8) | (x << 8)); }
static inline u16 htons(u16 x) { return ntohs(x); }
static inline u32 ntohl(u32 x) {
    return ((x & 0xFFu) << 24) | ((x & 0xFF00u) << 8) |
           ((x >> 8) & 0xFF00u) | ((x >> 24) & 0xFFu);
}
static inline u32 htonl(u32 x) { return ntohl(x); }

/* ============================================================
   VFS — Виртуальная файловая система
   КАНОНИЧЕСКИЕ определения. Использовать только отсюда.
   ============================================================ */

#define VFS_NAME_MAX  64
#define VFS_PATH_MAX  256
#define VFS_FILE_MAX  65536
#define MAX_FD        16

/* Типы узлов */
typedef enum {
    VFS_DIR    = 0,
    VFS_FILE   = 1,
    VFS_DEVICE = 2
} vfs_type_t;

/* Форвард-декларация для vfs_ops_t */
struct vfs_node;

/*
 * Таблица операций VFS.
 * Сигнатуры read/write принимают vfs_node_t* (не void*) для type-safety.
 * finddir — необязательное поле: NULL означает «поиск не поддерживается».
 */
typedef struct vfs_ops {
    i32  (*read)   (struct vfs_node *node, u32 offset, u32 len, void *buf);
    i32  (*write)  (struct vfs_node *node, u32 offset, u32 len, const void *buf);
    void (*open)   (struct vfs_node *node);
    void (*close)  (struct vfs_node *node);
    i32  (*readdir)(struct vfs_node *node, u32 index, char *name_out, u32 name_max);
    struct vfs_node *(*finddir)(struct vfs_node *node, const char *name);
} vfs_ops_t;

/* Узел VFS */
typedef struct vfs_node {
    char        name[VFS_NAME_MAX];
    vfs_type_t  type;
    u32         size;
    u32         inode;
    vfs_ops_t  *ops;
    struct vfs_node *parent, *child, *next;
    /* Для файлов: буфер данных (ramfs) */
    u8         *data;
    u32         data_cap;
    /* Расширенные поля (используются ext2 и другими ФС) */
    void       *priv;       /* приватные данные конкретного драйвера ФС */
    u32         uid;
    u32         gid;
    u32         mode;       /* POSIX-биты прав доступа */
    u32         flags;
} vfs_node_t;

/* Точки монтирования */
#define MAX_MOUNTS 8
typedef struct {
    char        path[128];
    vfs_node_t *root;
    bool        used;
} mount_t;

/* ============================================================
   UEFI BOOT INFO (для нативной UEFI загрузки)
   ============================================================ */
typedef struct {
    /* Указатели на UEFI таблицы */
    void *system_table;
    void *boot_services;
    void *runtime_services;

    /* Graphics Output Protocol */
    void *gop_protocol;
    u32   screen_width;
    u32   screen_height;
    u32   pixel_format;
    u64   framebuffer_addr;
    u32   framebuffer_pitch;

    /* Memory Map */
    void *memory_map;
    u64   memory_map_size;
    u64   memory_descriptor_size;

    /* Boot device */
    void *fs_protocol;
    void *image_handle;

    /* Flags */
    u32   uefi_mode : 1;    /* 1 = UEFI boot, 0 = legacy boot */
    u32   reserved : 31;
} uefi_boot_info_t;

/* ============================================================
   VMM — Виртуальное управление памятью
   ============================================================ */
#define PAGE_SIZE       4096u
#define USER_STACK_TOP  0xC0000000u  /* Верх стека userspace (3 ГБ) */

typedef struct vm_area {
    u32              start;
    u32              end;
    u32              flags;
    struct vm_area  *next;
} vm_area_t;

typedef struct {
    u64 *pd;   /* Page Directory PML4 (физический адрес, 64-bit) */
} vmm_ctx_t;

/* ============================================================
   CPU КОНТЕКСТ (для переключения задач)
   В 64-bit long mode используем 64-bit регистры.
   ============================================================ */
typedef struct PACKED {
    u64 rdi, rsi, rbp, rsp;
    u64 rbx, rdx, rcx, rax;
    u64 r8,  r9,  r10, r11;
    u64 r12, r13, r14, r15;
    u64 rip, rflags;
} cpu_ctx_t;

/*
 * Алиасы для обратной совместимости с 32-bit именами.
 * Позволяют компилировать старый код без изменений.
 */
#define eip    rip
#define esp    rsp
#define ebp    rbp
#define eflags rflags
#define eax    rax
#define ebx    rbx
#define ecx    rcx
#define edx    rdx
#define edi    rdi
#define esi    rsi

/* ============================================================
   TSS — Task State Segment (x86-64, ring 0/3 switch)
   В 64-bit long mode TSS имеет другую структуру (без сегментов).
   Используется для RSP0 (стек при переходе в ring 0) и IST.
   ============================================================ */
typedef struct PACKED {
    u32 _res0;       /* reserved */
    u64 rsp0;        /* Стек ring-0 (используется при syscall/interrupt) */
    u64 rsp1;        /* Стек ring-1 (обычно не используется) */
    u64 rsp2;        /* Стек ring-2 (обычно не используется) */
    u64 _res1;
    u64 ist[7];      /* IST (Interrupt Stack Table) записи 1..7 */
    u64 _res2;
    u16 _res3;
    u16 iomap_base;  /* Смещение до I/O Permission Bitmap */
} tss_t;

/* ============================================================
   ПРОЦЕССЫ
   ============================================================ */
#define MAX_PROCESSES   64
#define PROC_STACK_SIZE 8192

typedef enum {
    PROC_UNUSED  = 0,
    PROC_READY   = 1,
    PROC_RUNNING = 2,
    PROC_SLEEP   = 3,
    PROC_ZOMBIE  = 4,
    PROC_BLOCK   = 5   /* заблокирован (ожидание I/O и т.п.) */
} proc_state_t;

typedef struct process {
    u32         pid;
    u32         ppid;
    char        name[32];
    proc_state_t state;
    u32         priority;
    cpu_ctx_t   ctx;
    vmm_ctx_t   vmm;
    u64         stack_phys;  /* физический адрес стека (64-bit) */
    u32         sleep_until;
    u32         exit_code;
    u32         cpu_time;
    u32         vruntime;
    u32         brk;            /* текущий break (граница heap) */
    /* Userspace */
    u32         entry_point;    /* точка входа ELF */
    u32         user_stack;     /* вершина userspace-стека */
    bool        is_usermode;    /* процесс запущен в ring-3 */
    bool        is_waiting;     /* ожидает waitpid */
    u32         pending_signals;
    vm_area_t  *vma_list;       /* список виртуальных областей */
    /* Таблица открытых файлов */
    vfs_node_t *fd[MAX_FD];
    u32         fd_offset[MAX_FD];
} process_t;

/* ============================================================
   SYSCALL НОМЕРА (Linux i386 ABI + genesisOS расширения)
   ============================================================ */
#define SYS_EXIT      1
#define SYS_FORK      2
#define SYS_READ      3
#define SYS_WRITE     4
#define SYS_OPEN      5
#define SYS_CLOSE     6
#define SYS_WAITPID   7
#define SYS_GETPID    20
#define SYS_GETPPID   64
#define SYS_SLEEP     162
#define SYS_SPAWN     200   /* genesisOS-специфичный */
#define SYS_KILL      201
#define SYS_UPTIME    202
#define SYS_MKDIR     203
#define SYS_UNLINK    204
#define SYS_EXECVE    11
#define SYS_BRK       45
#define SYS_LSEEK     19
#define SYS_SOCKET    102
#define SYS_CONNECT   103
#define SYS_SEND      104
#define SYS_RECV      105

/* ============================================================
   ВАЛИДАЦИЯ ПОЛЬЗОВАТЕЛЬСКИХ УКАЗАТЕЛЕЙ (BUG-DUP-04 FIX)
   ============================================================ */
/* Userland адреса — выше 4KB (защита от NULL) и ниже 0xC0000000 (kernel space) */
#define USER_ADDR_MIN  0x1000u
#define USER_ADDR_MAX  0xBFFFFFFFu

/* Единая функция валидации указателей - используется во всех модулях */
static inline bool validate_user_ptr(u32 ptr, u32 len) {
    if(ptr < USER_ADDR_MIN) return false;       /* NULL или нижняя граница */
    if(ptr > USER_ADDR_MAX) return false;        /* kernel space */
    if(len > 0 && (ptr + len - 1) > USER_ADDR_MAX) return false; /* overflow */
    return true;
}

/* ============================================================
   ФЛАГИ СТРАНИЦ VMM
   ============================================================ */
#define PAGE_PRESENT  (1u << 0)
#define PAGE_RW       (1u << 1)
#define PAGE_USER     (1u << 2)
#define PAGE_4MB      (1u << 7)
#define PAGE_NOEXEC   (1u << 5)   /* NX bit для 64-bit */

/* ============================================================
   GUI — ЦВЕТА FRAMEBUFFER (32-bit ARGB/xRGB)
   ============================================================ */
#define RGB(r,g,b)       (((u32)(r)<<16)|((u32)(g)<<8)|(u32)(b))

#define COLOR_BG          RGB(8,  12, 22)
#define COLOR_PANEL       RGB(14, 20, 36)
#define COLOR_BORDER      RGB(40, 60, 100)
#define COLOR_TEXT        RGB(200,210,230)
#define COLOR_TEXT_DIM    RGB(100,120,150)
#define COLOR_WHITE       RGB(240,245,255)
#define COLOR_ACCENT      RGB(50, 120, 220)
#define COLOR_ACCENT2     RGB(80, 200, 160)
#define COLOR_WINDOW_BG   RGB(12, 18, 32)
#define COLOR_WARN        RGB(220,170, 20)
#define COLOR_DANGER      RGB(200, 50, 50)

/* ============================================================
   СЕТЬ — sockaddr_in_t
   ============================================================ */
typedef struct {
    u16 sin_family;
    u16 sin_port;
    u32 sin_addr;
    u8  sin_zero[8];
} sockaddr_in_t;

/* ============================================================
   ELF32 & ELF64
   ============================================================ */
#define ET_EXEC   2
#define EM_386    3
#define EM_X86_64 62
#define PT_LOAD   1
#define ELFCLASS32 1
#define ELFCLASS64 2

/* ELF32 */
typedef struct PACKED {
    u8  e_ident[16];
    u16 e_type;
    u16 e_machine;
    u32 e_version;
    u32 e_entry;
    u32 e_phoff;
    u32 e_shoff;
    u32 e_flags;
    u16 e_ehsize;
    u16 e_phentsize;
    u16 e_phnum;
    u16 e_shentsize;
    u16 e_shnum;
    u16 e_shstrndx;
} elf32_hdr_t;

typedef struct PACKED {
    u32 p_type;
    u32 p_offset;
    u32 p_vaddr;
    u32 p_paddr;
    u32 p_filesz;
    u32 p_memsz;
    u32 p_flags;
    u32 p_align;
} elf32_phdr_t;

/* ELF64 (x86_64) */
typedef struct PACKED {
    u8  e_ident[16];
    u16 e_type;
    u16 e_machine;
    u32 e_version;
    u64 e_entry;
    u64 e_phoff;
    u64 e_shoff;
    u32 e_flags;
    u16 e_ehsize;
    u16 e_phentsize;
    u16 e_phnum;
    u16 e_shentsize;
    u16 e_shnum;
    u16 e_shstrndx;
} elf64_hdr_t;

typedef struct PACKED {
    u32 p_type;
    u32 p_flags;
    u64 p_offset;
    u64 p_vaddr;
    u64 p_paddr;
    u64 p_filesz;
    u64 p_memsz;
    u64 p_align;
} elf64_phdr_t;

/* ============================================================
   ПРОТОТИПЫ ФУНКЦИЙ ЯДРА (экспортируемые из kernel.c)
   ============================================================ */

/* Строковые функции */
size_t   kstrlen(const char *s);
int      kstrcmp(const char *a, const char *b);
int      kstrncmp(const char *a, const char *b, size_t n);
char*    kstrncpy(char *d, const char *s, size_t n);
char*    kstrcat(char *d, const char *s);
void*    kmemset(void *s, int c, size_t n);
void*    kmemcpy(void *d, const void *s, size_t n);
int      kmemcmp(const void *a, const void *b, size_t n);
i32      katoi(const char *s);

/* Память */
void*    kmalloc(size_t sz);
void     kfree(void *p);
void*    kmalloc_aligned(size_t sz, size_t align);

/* VFS */
void        vfs_init(void);
vfs_node_t* vfs_root_get(void);
vfs_node_t* vfs_open(const char *path, u32 flags);
i32         vfs_read(vfs_node_t *n, u32 off, u32 len, void *buf);
i32         vfs_write(vfs_node_t *n, u32 off, u32 len, const void *buf);
void        vfs_close(vfs_node_t *n);
vfs_node_t* vfs_mkdir(const char *path);
vfs_node_t* vfs_create(const char *path);
vfs_node_t* vfs_traverse(vfs_node_t *root, const char *path);
void        vfs_pwd(vfs_node_t *node, char *buf, size_t max);
int         vfs_unlink(const char *path);
void        vfs_populate_default(void);

/* Процессы */
void        process_init(void);
u32         process_create(const char *name, u32 entry, u32 stack_size);
u64         process_create64(const char *name, u64 entry, u64 stack_size);
process_t*  process_get(u32 pid);
u32         process_current(void);
void        process_exit(u32 pid, u32 code);
int         process_kill(u32 pid);
void        process_sleep(u32 pid, u32 ms);
u32         process_count(void);
void        process_list(void (*cb)(process_t*));

/* Планировщик */
void        scheduler_tick(void);
void        schedule(void);
u32         scheduler_uptime_ms(void);

/* VMM */
void        vmm_init(void);
vmm_ctx_t   vmm_create_context(void);
vmm_ctx_t   vmm_clone_context(vmm_ctx_t *src);
void        vmm_destroy_context(vmm_ctx_t *ctx);
void        vmm_switch(vmm_ctx_t *ctx);
void        vmm_map(vmm_ctx_t *ctx, u64 virt, u64 phys, u32 flags);
void        vmm_unmap(vmm_ctx_t *ctx, u64 virt);
u64         vmm_virt_to_phys(vmm_ctx_t *ctx, u64 virt);
int         vmm_map_region(vmm_ctx_t *ctx, u64 virt, u64 size, u32 flags);

/* VMM64 - 64-bit extensions */
void        vmm_map64(vmm_ctx_t *ctx, u64 virt, u64 phys, u64 flags);
void        vmm_unmap64(vmm_ctx_t *ctx, u64 virt);
u64         vmm_virt_to_phys64(vmm_ctx_t *ctx, u64 virt);

/* ELF */
int         elf_validate(const u8 *data, u32 size);
int         elf_load(vfs_node_t *file, vmm_ctx_t *ctx, u64 *entry_out, u64 *stack_out);
int         elf_load_32(vfs_node_t *file, vmm_ctx_t *ctx, u32 *entry_out, u32 *stack_out);
int         elf_load_64(vfs_node_t *file, vmm_ctx_t *ctx, u64 *entry_out, u64 *stack_out);
u64         elf_spawn(const char *path, const char *argv0);

/* Context switch */
void        switch_context(cpu_ctx_t *old_ctx, cpu_ctx_t *new_ctx);

/* 64-bit usermode transition */
void        enter_usermode(u64 entry, u64 user_rsp);
void        tss_set_kernel_stack(u64 esp0);

/* Сеть */
void        net_init(void);
int         ksocket(int domain, int type, int proto);
int         kconnect(int fd, u32 ip, u16 port);
i32         ksend(int fd, const void *buf, u32 len);
i32         krecv(int fd, void *buf, u32 len);

/* Физическая память */
void        mm_init(u32 mem_kb);
u64         mm_alloc_page(void);
void        mm_free_page(u64 phys);  /* BUG-002 fix: u32 → u64, поддержка адресов выше 4GB */
u32         mm_free_kb(void);
u32         mm_total_kb(void);

/* ATA/IDE драйвер */
void        ata_init(void);
bool        ata_disk_exists(u32 disk_num);
u32         ata_read_sectors(u32 disk_num, u64 lba, u32 count, void *buf);
u32         ata_write_sectors(u32 disk_num, u64 lba, u32 count, const void *buf);

/* Сеть — NAL (Network Abstraction Layer) */
bool        net_available(void);
void        net_get_mac(u8 mac[6]);
u32         net_get_ip(void);

/* Таймер */
extern volatile u32 ticks;  /* глобальный счётчик тиков PIT (объявлен в kernel.c) */

/* ============================================================
   СОКЕТЫ — типы и домены
   ============================================================ */
#define AF_INET    2
#define SOCK_STREAM 1
#define SOCK_DGRAM  2
#define SOCK_RAW    3
#define IPPROTO_TCP 6
#define IPPROTO_UDP 17
u32         process_fork(void);
int         process_exec(const char *path, char *const argv[], char *const envp[]);
int         process_waitpid(u32 ppid, u32 cpid, u32 *status);
u32         _next_pid(void);  /* Глобальный генератор PID */
