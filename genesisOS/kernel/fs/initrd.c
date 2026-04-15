/*
 * genesisOS - InitRD (CPIO newc формат)
 * Разбор CPIO newc архива, построение VFS-дерева
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"

/* ---- Строковые хелперы ---- */
static size_t rd_strlen(const char *s){ size_t n=0; while(*s++)n++; return n; }
static int rd_strcmp(const char *a, const char *b){
    while(*a&&*a==*b){a++;b++;}return (u8)*a-(u8)*b; }
static void rd_strncpy(char *d, const char *s, size_t n){
    size_t i=0;for(;i<n-1&&s[i];i++)d[i]=s[i];d[i]=0; }

/* ---- CPIO newc заголовок (ASCII, 110 байт) ---- */
/*
 * Формат:
 *   070701<namesize><filesize><...>
 * Все поля: 8 hex символов ASCII.
 */
#define CPIO_MAGIC "070701"
#define CPIO_HDR_SIZE 110

typedef struct {
    char magic[6];      /* "070701" */
    char ino[8];
    char mode[8];
    char uid[8];
    char gid[8];
    char nlink[8];
    char mtime[8];
    char filesize[8];   /* размер данных */
    char devmajor[8];
    char devminor[8];
    char rdevmajor[8];
    char rdevminor[8];
    char namesize[8];   /* длина имени файла включая '\0' */
    char check[8];
} cpio_hdr_t;

/* Конвертировать 8-символьное hex поле в u32 */
static u32 hex8(const char *s) {
    u32 r = 0;
    for (int i = 0; i < 8; i++) {
        r <<= 4;
        char c = s[i];
        if (c >= '0' && c <= '9') r |= (u32)(c - '0');
        else if (c >= 'a' && c <= 'f') r |= (u32)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') r |= (u32)(c - 'A' + 10);
    }
    return r;
}

/* Выровнять n вверх до кратного align */
static inline u32 align_up(u32 n, u32 align) {
    return (n + align - 1) & ~(align - 1);
}

/* ---- Таблица файлов initrd ---- */
#define INITRD_MAX_FILES 128

typedef struct {
    char     name[128];
    const u8 *data;
    u32      size;
    bool     is_dir;
    bool     used;
} rd_file_t;

static rd_file_t rd_files[INITRD_MAX_FILES];
static u32       rd_file_count = 0;

static const u8 *initrd_start = NULL;
static u32       initrd_size  = 0;
static bool      initrd_ok    = false;

/* ---- Разбор CPIO архива ---- */
static void parse_cpio(void) {
    const u8 *ptr = initrd_start;
    const u8 *end = initrd_start + initrd_size;
    rd_file_count = 0;

    while (ptr + CPIO_HDR_SIZE <= end) {
        const cpio_hdr_t *hdr = (const cpio_hdr_t *)ptr;

        /* Проверка магии */
        if (hdr->magic[0]!='0'||hdr->magic[1]!='7'||hdr->magic[2]!='0'||
            hdr->magic[3]!='7'||hdr->magic[4]!='0'||hdr->magic[5]!='1')
            break;

        u32 namesize = hex8(hdr->namesize);
        u32 filesize = hex8(hdr->filesize);
        u32 mode     = hex8(hdr->mode);

        /* Смещение до имени файла */
        const char *filename = (const char *)(ptr + CPIO_HDR_SIZE);
        if (ptr + CPIO_HDR_SIZE + namesize > end) break;

        /* Проверка: TRAILER означает конец архива */
        if (rd_strcmp(filename, "TRAILER!!!") == 0) break;

        /* Смещение до данных (после имени, выровненного до 4) */
        u32 data_off = align_up(CPIO_HDR_SIZE + namesize, 4);
        const u8 *data = ptr + data_off;
        if (data + filesize > end) break;

        /* Тип: директория (mode & 0xF000 == 0x4000) */
        bool is_dir = (mode & 0xF000) == 0x4000;

        if (rd_file_count < INITRD_MAX_FILES) {
            rd_file_t *f = &rd_files[rd_file_count++];
            rd_strncpy(f->name, filename, 127);
            f->data   = data;
            f->size   = filesize;
            f->is_dir = is_dir;
            f->used   = true;
        }

        /* Следующий заголовок: после данных, выровненных до 4 */
        ptr += data_off + align_up(filesize, 4);
    }
}

/* ---- Публичный API ---- */

void initrd_init(void *addr, u32 size) {
    initrd_start = (const u8 *)addr;
    initrd_size  = size;
    initrd_ok    = false;
    rd_file_count = 0;

    if (!addr || size < CPIO_HDR_SIZE) return;

    /* Проверить CPIO магию */
    const cpio_hdr_t *hdr = (const cpio_hdr_t *)addr;
    if (hdr->magic[0]!='0'||hdr->magic[1]!='7'||hdr->magic[2]!='0'||
        hdr->magic[3]!='7'||hdr->magic[4]!='0'||hdr->magic[5]!='1')
        return;

    parse_cpio();
    initrd_ok = true;
}

const void *initrd_get_file(const char *name, u32 *out_size) {
    if (out_size) *out_size = 0;
    if (!initrd_ok || !name) return NULL;

    for (u32 i = 0; i < rd_file_count; i++) {
        if (!rd_files[i].used) continue;
        /* Сравнить имя (может начинаться с "./" в CPIO) */
        const char *fn = rd_files[i].name;
        if (fn[0]=='.'&&fn[1]=='/') fn += 2;
        if (rd_strcmp(fn, name) == 0) {
            if (out_size) *out_size = rd_files[i].size;
            return rd_files[i].data;
        }
    }
    return NULL;
}

/* Перечисление файлов: вернуть имя i-го файла или NULL */
const char *initrd_list(u32 index, u32 *out_size, bool *out_is_dir) {
    if (index >= rd_file_count) return NULL;
    rd_file_t *f = &rd_files[index];
    if (!f->used) return NULL;
    if (out_size)   *out_size   = f->size;
    if (out_is_dir) *out_is_dir = f->is_dir;
    return f->name;
}

bool initrd_ready(void)       { return initrd_ok; }
u32  initrd_total_size(void)  { return initrd_size; }
u32  initrd_file_count(void)  { return rd_file_count; }
