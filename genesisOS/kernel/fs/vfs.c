/*
 * genesisOS — VFS Extended (fs/vfs.c)
 * Расширенный VFS: таблица точек монтирования, разрешение путей.
 * Базовый in-RAM VFS реализован в kernel.c.
 *
 * ВАЖНО: все типы (vfs_node_t, vfs_ops_t, vfs_type_t и др.)
 * объявлены в include/genesis/genesis.h — не дублировать здесь.
 *
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"

/* ---- Локальные строковые функции (без libc) ---- */
static size_t vfs_strlen(const char *s){ size_t n=0; while(*s++)n++; return n; }
static int vfs_strcmp(const char *a, const char *b){
    while(*a&&*a==*b){a++;b++;} return (u8)*a-(u8)*b; }
static void vfs_strncpy(char *d, const char *s, size_t n){
    size_t i=0;for(;i<n-1&&s[i];i++)d[i]=s[i];d[i]=0; }
static void vfs_memset(void *s, int c, size_t n){ u8*p=s;while(n--)*p++=(u8)c; }

/* ---- Таблица точек монтирования ---- */
static mount_t mounts[MAX_MOUNTS];
static vfs_node_t *vfs_ext_root = NULL;
static u32 ext_next_inode = 1;

/* ---- Инициализация расширенного VFS ---- */
void vfs_ext_init(void) {
    vfs_memset(mounts, 0, sizeof(mounts));
    vfs_ext_root = NULL;
    ext_next_inode = 1;
}

/* ---- Создать узел (статический пул) ---- */
static vfs_node_t *vfs_alloc_node(const char *name, vfs_type_t type) {
    static vfs_node_t node_pool[512];
    static u32 pool_idx = 0;
    if (pool_idx >= 512) return NULL;
    vfs_node_t *n = &node_pool[pool_idx++];
    vfs_memset(n, 0, sizeof(*n));
    vfs_strncpy(n->name, name, VFS_NAME_MAX - 1);
    n->type  = type;
    n->inode = ext_next_inode++;
    return n;
}

/* ---- Монтирование ---- */
int vfs_mount(const char *path, vfs_node_t *root) {
    if (!path || !root) return -1;
    for (int i = 0; i < MAX_MOUNTS; i++) {
        if (!mounts[i].used) {
            vfs_strncpy(mounts[i].path, path, sizeof(mounts[i].path) - 1);
            mounts[i].root = root;
            mounts[i].used = true;
            if (vfs_strlen(path) == 1 && path[0] == '/')
                vfs_ext_root = root;
            return 0;
        }
    }
    return -1;
}

/* ---- Разбить путь на компоненты ---- */
static int split_path(const char *path, char parts[][VFS_NAME_MAX], int max_parts) {
    int n = 0;
    const char *p = path;
    if (*p == '/') p++;
    while (*p && n < max_parts) {
        int i = 0;
        while (*p && *p != '/' && i < VFS_NAME_MAX - 1)
            parts[n][i++] = *p++;
        parts[n][i] = 0;
        if (i > 0) n++;
        if (*p == '/') p++;
    }
    return n;
}

/* ---- Разрешение пути → узел ---- */
vfs_node_t *vfs_resolve(const char *path) {
    if (!path || !vfs_ext_root) return NULL;
    if (path[0] != '/') return NULL;
    if (vfs_strlen(path) == 1) return vfs_ext_root;

    char parts[16][VFS_NAME_MAX];
    int  n = split_path(path, parts, 16);
    vfs_node_t *cur = vfs_ext_root;

    for (int i = 0; i < n; i++) {
        if (!cur || cur->type != VFS_DIR) return NULL;
        if (vfs_strcmp(parts[i], ".") == 0) continue;
        if (vfs_strcmp(parts[i], "..") == 0) {
            if (cur->parent) cur = cur->parent;
            continue;
        }
        /* Используем finddir если есть, иначе линейный поиск */
        if (cur->ops && cur->ops->finddir) {
            cur = cur->ops->finddir(cur, parts[i]);
        } else {
            vfs_node_t *c = cur->child;
            vfs_node_t *found = NULL;
            while (c) {
                if (vfs_strcmp(c->name, parts[i]) == 0) { found = c; break; }
                c = c->next;
            }
            cur = found;
        }
        if (!cur) return NULL;
    }
    return cur;
}

/* ---- Встроенные операции файлов ---- */
static i32 builtin_read(vfs_node_t *n, u32 offset, u32 len, void *buf) {
    if (!n->data || offset >= n->size) return 0;
    u32 avail = n->size - offset;
    u32 cnt   = len < avail ? len : avail;
    u8 *src = n->data + offset;
    u8 *dst = (u8 *)buf;
    for (u32 i = 0; i < cnt; i++) dst[i] = src[i];
    return (i32)cnt;
}

static i32 builtin_write(vfs_node_t *n, u32 offset, u32 len, const void *buf) {
    if (!n->data) return -1;
    u32 end = offset + len;
    if (end > n->data_cap) end = n->data_cap;
    u32 cnt = end - offset;
    const u8 *src = (const u8 *)buf;
    for (u32 i = 0; i < cnt; i++) n->data[offset + i] = src[i];
    if (end > n->size) n->size = end;
    return (i32)cnt;
}

static i32 builtin_readdir(vfs_node_t *node, u32 index, char *name_out, u32 name_max) {
    vfs_node_t *c = node->child;
    u32 i = 0;
    while (c) {
        if (i == index) {
            vfs_strncpy(name_out, c->name, name_max - 1);
            return (i32)c->type;
        }
        c = c->next; i++;
    }
    return -1;
}

static vfs_node_t *builtin_finddir(vfs_node_t *node, const char *name) {
    vfs_node_t *c = node->child;
    while (c) {
        if (vfs_strcmp(c->name, name) == 0) return c;
        c = c->next;
    }
    return NULL;
}

static vfs_ops_t builtin_file_ops = {
    .read    = builtin_read,
    .write   = builtin_write,
    .open    = NULL,
    .close   = NULL,
    .readdir = NULL,
    .finddir = NULL
};

static vfs_ops_t builtin_dir_ops = {
    .read    = NULL,
    .write   = NULL,
    .open    = NULL,
    .close   = NULL,
    .readdir = builtin_readdir,
    .finddir = builtin_finddir
};

/* ---- Высокоуровневые операции ---- */

vfs_node_t *vfs_ext_mkdir(vfs_node_t *parent, const char *name) {
    if (!parent || !name) return NULL;
    vfs_node_t *n = vfs_alloc_node(name, VFS_DIR);
    if (!n) return NULL;
    n->ops    = &builtin_dir_ops;
    n->parent = parent;
    n->next   = parent->child;
    parent->child = n;
    return n;
}

vfs_node_t *vfs_mkfile(vfs_node_t *parent, const char *name,
                        u8 *data_buf, u32 data_cap) {
    if (!parent || !name) return NULL;
    vfs_node_t *n = vfs_alloc_node(name, VFS_FILE);
    if (!n) return NULL;
    n->ops      = &builtin_file_ops;
    n->parent   = parent;
    n->data     = data_buf;
    n->data_cap = data_cap;
    n->size     = 0;
    n->next     = parent->child;
    parent->child = n;
    return n;
}

i32 vfs_read_path(const char *path, u32 offset, u32 len, void *buf) {
    vfs_node_t *n = vfs_resolve(path);
    if (!n || n->type != VFS_FILE || !n->ops || !n->ops->read) return -1;
    return n->ops->read(n, offset, len, buf);
}

i32 vfs_write_path(const char *path, u32 offset, u32 len, const void *buf) {
    vfs_node_t *n = vfs_resolve(path);
    if (!n || n->type != VFS_FILE || !n->ops || !n->ops->write) return -1;
    return n->ops->write(n, offset, len, buf);
}

i32 vfs_readdir_path(const char *path, u32 index, char *name_out, u32 name_max) {
    vfs_node_t *n = vfs_resolve(path);
    if (!n || n->type != VFS_DIR || !n->ops || !n->ops->readdir) return -1;
    return n->ops->readdir(n, index, name_out, name_max);
}

bool vfs_exists(const char *path) { return vfs_resolve(path) != NULL; }

vfs_node_t *vfs_get_ext_root(void) { return vfs_ext_root; }
