/*
 * genesisOS — ext2 Filesystem Driver
 * Монтирование ext2-разделов с ATA-диска
 * Реализует: чтение superblock, group descriptors, inodes, чтение файлов
 * Только чтение (read-only). Запись — TODO.
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"

/* ============================================================
   EXT2 СТРУКТУРЫ (согласно спецификации ext2)
   ============================================================ */

/* Superblock — всегда на offset 1024 от начала раздела */
typedef struct PACKED {
    u32 s_inodes_count;
    u32 s_blocks_count;
    u32 s_r_blocks_count;
    u32 s_free_blocks_count;
    u32 s_free_inodes_count;
    u32 s_first_data_block;  /* обычно 0 или 1 */
    u32 s_log_block_size;    /* 1024 << s_log_block_size = block_size */
    u32 s_log_frag_size;
    u32 s_blocks_per_group;
    u32 s_frags_per_group;
    u32 s_inodes_per_group;
    u32 s_mtime;
    u32 s_wtime;
    u16 s_mnt_count;
    u16 s_max_mnt_count;
    u16 s_magic;             /* 0xEF53 */
    u16 s_state;
    u16 s_errors;
    u16 s_minor_rev_level;
    u32 s_lastcheck;
    u32 s_checkinterval;
    u32 s_creator_os;
    u32 s_rev_level;
    u16 s_def_resuid;
    u16 s_def_resgid;
    /* EXT2_DYNAMIC_REV */
    u32 s_first_ino;
    u16 s_inode_size;
    u16 s_block_group_nr;
    u32 s_feature_compat;
    u32 s_feature_incompat;
    u32 s_feature_ro_compat;
    u8  s_uuid[16];
    char s_volume_name[16];
    char s_last_mounted[64];
    u32 s_algo_bitmap;
    /* Padding to 1024 bytes */
} ext2_superblock_t;

#define EXT2_MAGIC       0xEF53
#define EXT2_GOOD_OLD_REV 0
#define EXT2_DYNAMIC_REV  1

/* Block Group Descriptor */
typedef struct PACKED {
    u32 bg_block_bitmap;
    u32 bg_inode_bitmap;
    u32 bg_inode_table;
    u16 bg_free_blocks_count;
    u16 bg_free_inodes_count;
    u16 bg_used_dirs_count;
    u16 bg_pad;
    u8  bg_reserved[12];
} ext2_bgd_t;

/* Inode */
typedef struct PACKED {
    u16 i_mode;
    u16 i_uid;
    u32 i_size;
    u32 i_atime;
    u32 i_ctime;
    u32 i_mtime;
    u32 i_dtime;
    u16 i_gid;
    u16 i_links_count;
    u32 i_blocks;       /* в 512-байтных блоках */
    u32 i_flags;
    u32 i_osd1;
    u32 i_block[15];    /* 12 direct + 1 indirect + 1 dindirect + 1 tindirect */
    u32 i_generation;
    u32 i_file_acl;
    u32 i_dir_acl;
    u32 i_faddr;
    u8  i_osd2[12];
} ext2_inode_t;

/* Режимы inode */
#define EXT2_S_IFREG  0x8000
#define EXT2_S_IFDIR  0x4000
#define EXT2_S_IFLNK  0xA000
#define EXT2_S_IFMT   0xF000

/* Directory entry */
typedef struct PACKED {
    u32 inode;
    u16 rec_len;
    u8  name_len;
    u8  file_type;
    char name[256];  /* реальная длина = name_len */
} ext2_dirent_t;

/* File types */
#define EXT2_FT_UNKNOWN  0
#define EXT2_FT_REG_FILE 1
#define EXT2_FT_DIR      2
#define EXT2_FT_SYMLINK  7

/* ============================================================
   Ext2 Mount Info
   ============================================================ */
#define MAX_EXT2_MOUNTS 4

typedef struct {
    bool           mounted;
    u32            disk_num;
    u32            part_lba;    /* начало раздела в секторах */
    u32            block_size;  /* в байтах */
    u32            inodes_per_group;
    u32            blocks_per_group;
    u32            inode_size;
    u32            first_data_block;
    u32            bgd_block;   /* блок с таблицей group descriptors */
    ext2_superblock_t sb;
} ext2_mount_t;

static ext2_mount_t mounts[MAX_EXT2_MOUNTS];

/* ============================================================
   Вспомогательные функции чтения блоков с диска
   ============================================================ */
static bool ext2_read_block(ext2_mount_t *m, u32 block_num, void *buf) {
    /* block_num → LBA секторы */
    /* BUG-011 fix: удалено первое присваивание lba с first_data_block —
     * оно было мёртвым кодом (сразу перезаписывалось). block_num
     * в ext2 является абсолютным номером блока, поэтому корректна
     * только формула без first_data_block. */
    u32 sectors_per_block = m->block_size / 512;
    u32 lba = m->part_lba + block_num * sectors_per_block;
    return ata_read_sectors(m->disk_num, lba, sectors_per_block, buf);
}

/* Прочитать inode по номеру */
static bool ext2_read_inode(ext2_mount_t *m, u32 inode_num, ext2_inode_t *out) {
    if (inode_num == 0) return false;
    u32 group     = (inode_num - 1) / m->inodes_per_group;
    u32 index     = (inode_num - 1) % m->inodes_per_group;

    /* Читаем BGD для группы */
    u8 *bgd_buf = (u8 *)kmalloc(m->block_size);
    if (!bgd_buf) return false;

    if (!ext2_read_block(m, m->bgd_block, bgd_buf)) {
        kfree(bgd_buf); return false;
    }

    u32 bgds_per_block = m->block_size / sizeof(ext2_bgd_t);
    u32 bgd_block_idx  = group / bgds_per_block;
    u32 bgd_idx        = group % bgds_per_block;

    if (bgd_block_idx > 0) {
        if (!ext2_read_block(m, m->bgd_block + bgd_block_idx, bgd_buf)) {
            kfree(bgd_buf); return false;
        }
    }

    ext2_bgd_t *bgd = (ext2_bgd_t *)bgd_buf + bgd_idx;
    u32 inode_table_block = bgd->bg_inode_table;

    /* Вычисляем смещение внутри inode table */
    u32 inode_table_offset = index * m->inode_size;
    u32 block_within_table = inode_table_offset / m->block_size;
    u32 offset_within_block = inode_table_offset % m->block_size;

    u8 *block_buf = (u8 *)kmalloc(m->block_size);
    if (!block_buf) { kfree(bgd_buf); return false; }

    if (!ext2_read_block(m, inode_table_block + block_within_table, block_buf)) {
        kfree(block_buf); kfree(bgd_buf); return false;
    }

    kmemcpy(out, block_buf + offset_within_block, sizeof(ext2_inode_t));
    kfree(block_buf);
    kfree(bgd_buf);
    return true;
}

/* Читаем данные из блока inode (поддерживаем только direct blocks) */
static u32 ext2_read_file_data(ext2_mount_t *m, ext2_inode_t *inode,
                                u32 offset, u32 len, void *buf_out) {
    u32 file_size = inode->i_size;
    if (offset >= file_size) return 0;
    if (offset + len > file_size) len = file_size - offset;

    u8 *block_buf = (u8 *)kmalloc(m->block_size);
    if (!block_buf) return 0;

    u32 read_total = 0;
    u8 *out = (u8 *)buf_out;

    while (len > 0) {
        u32 block_idx    = offset / m->block_size;
        u32 block_offset = offset % m->block_size;
        u32 chunk        = m->block_size - block_offset;
        if (chunk > len) chunk = len;

        u32 phys_block = 0;

        if (block_idx < 12) {
            /* Прямые блоки */
            phys_block = inode->i_block[block_idx];
        } else if (block_idx < 12 + m->block_size / 4) {
            /* Одинарная косвенная ссылка */
            u32 *ind_buf = (u32 *)kmalloc(m->block_size);
            if (ind_buf) {
                ext2_read_block(m, inode->i_block[12], ind_buf);
                phys_block = ind_buf[block_idx - 12];
                kfree(ind_buf);
            }
        }
        /* TODO: двойная и тройная косвенные */

        if (phys_block && ext2_read_block(m, phys_block, block_buf)) {
            kmemcpy(out + read_total, block_buf + block_offset, chunk);
        } else {
            kmemset(out + read_total, 0, chunk); /* пустые блоки */
        }

        offset     += chunk;
        len        -= chunk;
        read_total += chunk;
    }

    kfree(block_buf);
    return read_total;
}

/* ============================================================
   VFS ops для ext2
   ============================================================ */
typedef struct {
    ext2_mount_t *mount;
    u32           inode_num;
    ext2_inode_t  inode;
} ext2_node_priv_t;

static i32 ext2_vfs_read(vfs_node_t *n, u32 off, u32 len, void *buf) {
    ext2_node_priv_t *priv = (ext2_node_priv_t *)n->priv;
    if (!priv) return -1;
    return (i32)ext2_read_file_data(priv->mount, &priv->inode, off, len, buf);
}

static i32 ext2_vfs_readdir(vfs_node_t *n, u32 idx, char *name, u32 max) {
    ext2_node_priv_t *priv = (ext2_node_priv_t *)n->priv;
    if (!priv) return 0;

    ext2_mount_t *m = priv->mount;
    ext2_inode_t *inode = &priv->inode;
    u32 dir_size = inode->i_size;

    u8 *block_buf = (u8 *)kmalloc(m->block_size);
    if (!block_buf) return 0;

    u32 current_idx = 0;
    u32 offset = 0;

    while (offset < dir_size) {
        u32 block_in_file = offset / m->block_size;
        u32 phys_block    = 0;
        if (block_in_file < 12) phys_block = inode->i_block[block_in_file];
        if (!phys_block || !ext2_read_block(m, phys_block, block_buf)) {
            offset += m->block_size;
            continue;
        }

        u32 blk_off = offset % m->block_size;
        while (blk_off < m->block_size) {
            ext2_dirent_t *de = (ext2_dirent_t *)(block_buf + blk_off);
            if (de->rec_len == 0) break;
            if (de->inode != 0) {
                if (de->name_len > 0 &&
                    !(de->name_len == 1 && de->name[0] == '.') &&
                    !(de->name_len == 2 && de->name[0] == '.' && de->name[1] == '.')) {
                    if (current_idx == idx) {
                        u32 copy_len = de->name_len;
                        if (copy_len >= max) copy_len = max - 1;
                        kmemcpy(name, de->name, copy_len);
                        name[copy_len] = 0;
                        kfree(block_buf);
                        return 1;
                    }
                    current_idx++;
                }
            }
            blk_off += de->rec_len;
        }
        offset += m->block_size;
    }

    kfree(block_buf);
    return 0;
}

static vfs_node_t *ext2_vfs_finddir(vfs_node_t *n, const char *name_find);

static vfs_ops_t ext2_ops = {
    .read    = ext2_vfs_read,
    .write   = NULL,   /* read-only */
    .open    = NULL,
    .close   = NULL,
    .readdir = ext2_vfs_readdir,
    .finddir = ext2_vfs_finddir,
};

/* Создать vfs_node_t из ext2 inode */
static vfs_node_t *ext2_make_node(ext2_mount_t *m, u32 inode_num, const char *name) {
    ext2_inode_t inode;
    if (!ext2_read_inode(m, inode_num, &inode)) return NULL;

    vfs_node_t *node = (vfs_node_t *)kmalloc(sizeof(vfs_node_t));
    if (!node) return NULL;
    kmemset(node, 0, sizeof(vfs_node_t));

    kstrncpy(node->name, name, VFS_NAME_MAX - 1);
    node->inode = inode_num;
    node->size  = inode.i_size;
    node->uid   = inode.i_uid;
    node->gid   = inode.i_gid;
    node->mode  = inode.i_mode;
    node->ops   = &ext2_ops;

    u16 fmt = inode.i_mode & EXT2_S_IFMT;
    if (fmt == EXT2_S_IFREG)  node->type = VFS_FILE;
    else if (fmt == EXT2_S_IFDIR) node->type = VFS_DIR;
    else                          node->type = VFS_FILE;

    ext2_node_priv_t *priv = (ext2_node_priv_t *)kmalloc(sizeof(ext2_node_priv_t));
    if (!priv) { kfree(node); return NULL; }
    priv->mount     = m;
    priv->inode_num = inode_num;
    priv->inode     = inode;
    node->priv = priv;

    return node;
}

static vfs_node_t *ext2_vfs_finddir(vfs_node_t *n, const char *name_find) {
    ext2_node_priv_t *priv = (ext2_node_priv_t *)n->priv;
    if (!priv) return NULL;

    ext2_mount_t *m     = priv->mount;
    ext2_inode_t *inode = &priv->inode;
    u32 dir_size = inode->i_size;

    u8 *block_buf = (u8 *)kmalloc(m->block_size);
    if (!block_buf) return NULL;

    u32 offset = 0;
    while (offset < dir_size) {
        u32 block_in_file = offset / m->block_size;
        u32 phys_block    = 0;
        if (block_in_file < 12) phys_block = inode->i_block[block_in_file];
        if (!phys_block || !ext2_read_block(m, phys_block, block_buf)) {
            offset += m->block_size;
            continue;
        }

        u32 blk_off = offset % m->block_size;
        while (blk_off < m->block_size) {
            ext2_dirent_t *de = (ext2_dirent_t *)(block_buf + blk_off);
            if (de->rec_len == 0) break;
            if (de->inode != 0 && de->name_len > 0) {
                char entry_name[256];
                u32 nl = de->name_len;
                if (nl > 255) nl = 255;
                kmemcpy(entry_name, de->name, nl);
                entry_name[nl] = 0;
                if (kstrcmp(entry_name, name_find) == 0) {
                    u32 found_inode = de->inode;
                    kfree(block_buf);
                    return ext2_make_node(m, found_inode, name_find);
                }
            }
            blk_off += de->rec_len;
        }
        offset += m->block_size;
    }

    kfree(block_buf);
    return NULL;
}

/* ============================================================
   Монтирование ext2
   ============================================================ */
int ext2_mount(u32 disk_num, u32 part_lba, vfs_node_t *mountpoint) {
    /* Находим свободный слот */
    int slot = -1;
    for (int i = 0; i < MAX_EXT2_MOUNTS; i++) {
        if (!mounts[i].mounted) { slot = i; break; }
    }
    if (slot == -1) return -1;

    ext2_mount_t *m = &mounts[slot];
    kmemset(m, 0, sizeof(*m));
    m->disk_num = disk_num;
    m->part_lba = part_lba;

    /* Superblock всегда на смещении 1024 байт = LBA+2 (при 512б/сектор) */
    u8 sb_buf[1024];
    if (!ata_read_sectors(disk_num, part_lba + 2, 2, sb_buf)) {
        kprintf("[ext2] Ошибка чтения superblock (disk=%u, lba=%u)\n",
                disk_num, part_lba);
        return -2;
    }

    kmemcpy(&m->sb, sb_buf, sizeof(ext2_superblock_t));

    if (m->sb.s_magic != EXT2_MAGIC) {
        kprintf("[ext2] Не ext2! magic=0x%x (ожидалось 0x%x)\n",
                m->sb.s_magic, EXT2_MAGIC);
        return -3;
    }

    m->block_size       = 1024u << m->sb.s_log_block_size;
    m->inodes_per_group = m->sb.s_inodes_per_group;
    m->blocks_per_group = m->sb.s_blocks_per_group;
    m->inode_size       = (m->sb.s_rev_level >= EXT2_DYNAMIC_REV)
                          ? m->sb.s_inode_size : 128;
    m->first_data_block = m->sb.s_first_data_block;
    /* BGD начинается в блоке после superblock */
    m->bgd_block        = m->first_data_block + 1;

    m->mounted = true;

    kprintf("[ext2] Раздел смонтирован: disk=%u lba=%u bs=%u inodes=%u\n",
            disk_num, part_lba, m->block_size, m->sb.s_inodes_count);

    /* Создаём корневой узел (inode 2) и делаем его корнем mountpoint */
    vfs_node_t *root = ext2_make_node(m, 2, mountpoint->name);
    if (!root) return -4;

    /* Копируем ops и priv в mountpoint */
    mountpoint->ops   = root->ops;
    mountpoint->priv  = root->priv;
    mountpoint->type  = VFS_DIR;
    mountpoint->inode = 2;
    kfree(root);

    return 0;
}
