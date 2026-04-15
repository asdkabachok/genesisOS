#include "../../include/genesis/genesis.h"

/*
 * genesisOS - NVMe Driver
 * Поддержка NVMe SSD (PCIe) накопителей
 * Совместимо с NVMe 1.0+ / Linux-уровень производительности
 * Лицензия: MIT
 */

// u64 defined in genesis.h

#define true  1

/* ===== I/O порты (используем hw_detect.c определения) ===== */
// outb removed: genesis.h
// outl removed: genesis.h
// inl removed: genesis.h
// io_wait removed: genesis.h

/* ===== NVMe регистры (MMIO) ===== */
#define NVME_REG_CAP      0x00   /* Controller Capabilities (64-bit) */
#define NVME_REG_VS       0x08   /* Version */
#define NVME_REG_INTMS    0x0C   /* Interrupt Mask Set */
#define NVME_REG_INTMC    0x10   /* Interrupt Mask Clear */
#define NVME_REG_CC       0x14   /* Controller Configuration */
#define NVME_REG_CSTS     0x1C   /* Controller Status */
#define NVME_REG_AQA      0x24   /* Admin Queue Attributes */
#define NVME_REG_ASQ      0x28   /* Admin Submission Queue Base (64-bit) */
#define NVME_REG_ACQ      0x30   /* Admin Completion Queue Base (64-bit) */

/* CC bits */
#define NVME_CC_EN        (1 << 0)   /* Enable */
#define NVME_CC_CSS_NVM   (0 << 4)   /* NVM Command Set */
#define NVME_CC_MPS_4K    (0 << 7)   /* Memory Page Size 4096 */
#define NVME_CC_AMS_RR    (0 << 11)  /* Arbitration: Round Robin */
#define NVME_CC_IOSQES    (6 << 16)  /* I/O SQ Entry Size: 64B */
#define NVME_CC_IOCQES    (4 << 20)  /* I/O CQ Entry Size: 16B */

/* CSTS bits */
#define NVME_CSTS_RDY     (1 << 0)
#define NVME_CSTS_CFS     (1 << 1)   /* Controller Fatal Status */

/* Opcodes */
#define NVME_ADMIN_CREATE_IOSQ  0x01
#define NVME_ADMIN_CREATE_IOCQ  0x05
#define NVME_ADMIN_IDENTIFY     0x06
#define NVME_IO_WRITE           0x01
#define NVME_IO_READ            0x02

/* ===== Структуры NVMe ===== */

/* Submission Queue Entry (64 bytes) */
typedef struct __attribute__((packed)) {
    u8  opc;        /* Opcode */
    u8  fuse;       /* Fused Operation */
    u16 cid;        /* Command Identifier */
    u32 nsid;       /* Namespace ID */
    u64 rsvd;
    u64 mptr;       /* Metadata Pointer */
    u64 prp1;       /* PRP Entry 1 */
    u64 prp2;       /* PRP Entry 2 */
    u32 cdw10;
    u32 cdw11;
    u32 cdw12;
    u32 cdw13;
    u32 cdw14;
    u32 cdw15;
} nvme_sqe_t;

/* Completion Queue Entry (16 bytes) */
typedef struct __attribute__((packed)) {
    u32 dw0;        /* Command Specific */
    u32 dw1;        /* Reserved */
    u16 sqhd;       /* SQ Head Pointer */
    u16 sqid;       /* SQ Identifier */
    u16 cid;        /* Command Identifier */
    u16 status;     /* Status Field + Phase */
} nvme_cqe_t;

/* Identify Controller Data (4096 bytes, ключевые поля) */
typedef struct __attribute__((packed)) {
    u16 vid;            /* PCI Vendor ID */
    u16 ssvid;
    char sn[20];        /* Serial Number */
    char mn[40];        /* Model Number */
    char fr[8];         /* Firmware Revision */
    u8   rab;
    u8   ieee[3];
    u8   cmic;
    u8   mdts;          /* Max Data Transfer Size (2^n * page_size) */
    u8   rsvd[178];
    u32  oacs;          /* Optional Admin Command Support */
    u8   acl;
    u8   aerl;
    u8   frmw;
    u8   lpa;
    u8   elpe;
    u8   npss;
    u8   avscc;
    u8   apsta;
    u8   rsvd2[246];
    u8   sqes;          /* SQ Entry Size */
    u8   cqes;          /* CQ Entry Size */
    u8   rsvd3[2];
    u32  nn;            /* Number of Namespaces */
    u8   rsvd4[3716];
} nvme_identify_ctrl_t;

/* Identify Namespace Data */
typedef struct __attribute__((packed)) {
    u64 nsze;           /* Namespace Size (sectors) */
    u64 ncap;           /* Namespace Capacity */
    u64 nuse;           /* Namespace Utilization */
    u8  nsfeat;
    u8  nlbaf;          /* Number of LBA Formats - 1 */
    u8  flbas;          /* Formatted LBA Size */
    u8  mc;
    u8  dpc;
    u8  dps;
    u8  rsvd[74];
    u32 lbaf[16];       /* LBA Format Support */
    u8  rsvd2[3968];
} nvme_identify_ns_t;

/* ===== Размер очередей ===== */
#define NVME_ADMIN_QUEUE_DEPTH  4
#define NVME_IO_QUEUE_DEPTH     64
#define NVME_PAGE_SIZE          4096
#define NVME_MAX_CONTROLLERS    4
#define NVME_SECTOR_SIZE        512

/* ===== Выровненная статическая память для DMA ===== */
/* Расположена в области 8-16MB (после heap) */
#define NVME_MEM_BASE   0x800000   /* 8MB */

/* Очереди для 1 контроллера */
static nvme_sqe_t nvme_asq[NVME_ADMIN_QUEUE_DEPTH]  __attribute__((aligned(4096)));
static nvme_cqe_t nvme_acq[NVME_ADMIN_QUEUE_DEPTH]  __attribute__((aligned(4096)));
static nvme_sqe_t nvme_iosq[NVME_IO_QUEUE_DEPTH]    __attribute__((aligned(4096)));
static nvme_cqe_t nvme_iocq[NVME_IO_QUEUE_DEPTH]    __attribute__((aligned(4096)));
static u8         nvme_iobuf[NVME_PAGE_SIZE * 8]     __attribute__((aligned(4096)));
static nvme_identify_ctrl_t nvme_id_ctrl             __attribute__((aligned(4096)));
static nvme_identify_ns_t   nvme_id_ns               __attribute__((aligned(4096)));

/* ===== Состояние контроллера ===== */
typedef struct {
    volatile u8 *bar;       /* MMIO base address */
    u32  version;
    u32  asq_tail;
    u32  acq_head;
    u8   asq_phase;
    u32  iosq_tail;
    u32  iocq_head;
    u8   iocq_phase;
    u16  cid_counter;
    u64  ns_size;           /* Namespace size in sectors */
    u32  lba_size;          /* LBA size in bytes */
    char model[41];
    char serial[21];
    bool exists;
    bool initialized;
} nvme_ctrl_t;

static nvme_ctrl_t nvme_ctrl;

/* ===== Вспомогательные: MMIO чтение/запись ===== */

static inline u32 nvme_read32(u32 offset) {
    volatile u32 *ptr = (volatile u32*)(nvme_ctrl.bar + offset);
    return *ptr;
}

static inline void nvme_write32(u32 offset, u32 val) {
    volatile u32 *ptr = (volatile u32*)(nvme_ctrl.bar + offset);
    *ptr = val;
}

static inline u64 nvme_read64(u32 offset) {
    u32 lo = nvme_read32(offset);
    u32 hi = nvme_read32(offset + 4);
    return ((u64)hi << 32) | lo;
}

static inline void nvme_write64(u32 offset, u64 val) {
    nvme_write32(offset,     (u32)(val & 0xFFFFFFFF));
    nvme_write32(offset + 4, (u32)(val >> 32));
}

/* ===== Дверной звонок (doorbell) ===== */
/* Doorbell registers начинаются с 0x1000, шаг = 2 * (4 << dstrd) */

static inline u32 nvme_dstrd(void) {
    u64 cap = nvme_read64(NVME_REG_CAP);
    return (u32)((cap >> 32) & 0xF);
}

static void nvme_sq_doorbell(u32 qid, u32 tail) {
    u32 stride = 4 << nvme_dstrd();
    u32 offset = 0x1000 + (2 * qid * stride);
    nvme_write32(offset, tail);
}

static void nvme_cq_doorbell(u32 qid, u32 head) {
    u32 stride = 4 << nvme_dstrd();
    u32 offset = 0x1000 + ((2 * qid + 1) * stride);
    nvme_write32(offset, head);
}

/* ===== Ожидание с таймаутом ===== */
static bool nvme_wait_csts_rdy(u32 timeout_ms) {
    for (u32 i = 0; i < timeout_ms * 1000; i++) {
        u32 csts = nvme_read32(NVME_REG_CSTS);
        if (csts & NVME_CSTS_CFS) return false; /* Fatal error */
        if (csts & NVME_CSTS_RDY) return true;
        io_wait();
    }
    return false;
}

static bool nvme_wait_not_rdy(u32 timeout_ms) {
    for (u32 i = 0; i < timeout_ms * 1000; i++) {
        if (!(nvme_read32(NVME_REG_CSTS) & NVME_CSTS_RDY)) return true;
        io_wait();
    }
    return false;
}

/* ===== Отправка Admin команды ===== */
static bool nvme_admin_submit(nvme_sqe_t *cmd) {
    u32 tail = nvme_ctrl.asq_tail;
    nvme_asq[tail] = *cmd;
    nvme_asq[tail].cid = ++nvme_ctrl.cid_counter;
    tail = (tail + 1) % NVME_ADMIN_QUEUE_DEPTH;
    nvme_ctrl.asq_tail = tail;
    nvme_sq_doorbell(0, tail);
    return true;
}

/* Ожидание завершения Admin команды */
static bool nvme_admin_wait(u16 cid) {
    for (u32 i = 0; i < 100000; i++) {
        nvme_cqe_t *cqe = &nvme_acq[nvme_ctrl.acq_head];
        u8 phase = (cqe->status & 1);
        if (phase != nvme_ctrl.asq_phase) {
            /* нет завершённых команд */
            io_wait();
            continue;
        }
        /* Команда завершена */
        bool ok = ((cqe->status >> 1) & 0x7FF) == 0; /* SCT=0, SC=0 → success */
        nvme_ctrl.acq_head = (nvme_ctrl.acq_head + 1) % NVME_ADMIN_QUEUE_DEPTH;
        if (nvme_ctrl.acq_head == 0) nvme_ctrl.asq_phase ^= 1;
        nvme_cq_doorbell(0, nvme_ctrl.acq_head);
        (void)cid;
        return ok;
    }
    return false;
}

/* ===== Команда Identify ===== */
static bool nvme_identify_controller(void) {
    nvme_sqe_t cmd;
    for (u32 i = 0; i < sizeof(cmd); i++) ((u8*)&cmd)[i] = 0;
    cmd.opc   = NVME_ADMIN_IDENTIFY;
    cmd.nsid  = 0;
    cmd.prp1  = (u64)(u32)&nvme_id_ctrl;
    cmd.prp2  = 0;
    cmd.cdw10 = 1; /* CNS=1: Identify Controller */

    if (!nvme_admin_submit(&cmd)) return false;
    return nvme_admin_wait(cmd.cid);
}

static bool nvme_identify_namespace(u32 nsid) {
    nvme_sqe_t cmd;
    for (u32 i = 0; i < sizeof(cmd); i++) ((u8*)&cmd)[i] = 0;
    cmd.opc   = NVME_ADMIN_IDENTIFY;
    cmd.nsid  = nsid;
    cmd.prp1  = (u64)(u32)&nvme_id_ns;
    cmd.prp2  = 0;
    cmd.cdw10 = 0; /* CNS=0: Identify Namespace */

    if (!nvme_admin_submit(&cmd)) return false;
    return nvme_admin_wait(cmd.cid);
}

/* ===== Создание I/O очередей ===== */
static bool nvme_create_iocq(void) {
    nvme_sqe_t cmd;
    for (u32 i = 0; i < sizeof(cmd); i++) ((u8*)&cmd)[i] = 0;
    cmd.opc   = NVME_ADMIN_CREATE_IOCQ;
    cmd.prp1  = (u64)(u32)nvme_iocq;
    cmd.cdw10 = 1 | ((NVME_IO_QUEUE_DEPTH - 1) << 16); /* QID=1, QSIZE */
    cmd.cdw11 = 1; /* PC=1: Physically Contiguous */

    if (!nvme_admin_submit(&cmd)) return false;
    return nvme_admin_wait(cmd.cid);
}

static bool nvme_create_iosq(void) {
    nvme_sqe_t cmd;
    for (u32 i = 0; i < sizeof(cmd); i++) ((u8*)&cmd)[i] = 0;
    cmd.opc   = NVME_ADMIN_CREATE_IOSQ;
    cmd.prp1  = (u64)(u32)nvme_iosq;
    cmd.cdw10 = 1 | ((NVME_IO_QUEUE_DEPTH - 1) << 16); /* QID=1, QSIZE */
    cmd.cdw11 = 1 | (1 << 16); /* PC=1, CQID=1 */

    if (!nvme_admin_submit(&cmd)) return false;
    return nvme_admin_wait(cmd.cid);
}

/* ===== I/O операции ===== */

static bool nvme_io_wait(u16 cid) {
    for (u32 i = 0; i < 1000000; i++) {
        nvme_cqe_t *cqe = &nvme_iocq[nvme_ctrl.iocq_head];
        u8 phase = (cqe->status & 1);
        if (phase != nvme_ctrl.iocq_phase) {
            io_wait();
            continue;
        }
        bool ok = ((cqe->status >> 1) & 0x7FF) == 0;
        nvme_ctrl.iocq_head = (nvme_ctrl.iocq_head + 1) % NVME_IO_QUEUE_DEPTH;
        if (nvme_ctrl.iocq_head == 0) nvme_ctrl.iocq_phase ^= 1;
        nvme_cq_doorbell(1, nvme_ctrl.iocq_head);
        (void)cid;
        return ok;
    }
    return false;
}

/* Чтение секторов с NVMe (LBA + count → buffer) */
bool nvme_read_sectors(u64 slba, u32 count, void *buf) {
    if (!nvme_ctrl.initialized || !nvme_ctrl.exists) return false;
    if (count == 0 || count > 8) return false; /* макс 8 страниц */

    nvme_sqe_t cmd;
    for (u32 i = 0; i < sizeof(cmd); i++) ((u8*)&cmd)[i] = 0;
    cmd.opc   = NVME_IO_READ;
    cmd.nsid  = 1;
    cmd.prp1  = (u64)(u32)nvme_iobuf;
    cmd.prp2  = (count > (NVME_PAGE_SIZE / nvme_ctrl.lba_size))
                ? (u64)(u32)(nvme_iobuf + NVME_PAGE_SIZE) : 0;
    cmd.cdw10 = (u32)(slba & 0xFFFFFFFF);
    cmd.cdw11 = (u32)(slba >> 32);
    cmd.cdw12 = count - 1; /* 0-based */

    u32 tail = nvme_ctrl.iosq_tail;
    cmd.cid = ++nvme_ctrl.cid_counter;
    nvme_iosq[tail] = cmd;
    tail = (tail + 1) % NVME_IO_QUEUE_DEPTH;
    nvme_ctrl.iosq_tail = tail;
    nvme_sq_doorbell(1, tail);

    if (!nvme_io_wait(cmd.cid)) return false;

    /* Копируем из DMA буфера */
    u8 *dst = (u8*)buf;
    u8 *src = nvme_iobuf;
    u32 bytes = count * nvme_ctrl.lba_size;
    for (u32 i = 0; i < bytes; i++) dst[i] = src[i];

    return true;
}

/* Запись секторов */
bool nvme_write_sectors(u64 slba, u32 count, const void *buf) {
    if (!nvme_ctrl.initialized || !nvme_ctrl.exists) return false;
    if (count == 0 || count > 8) return false;

    /* Копируем в DMA буфер */
    const u8 *src = (const u8*)buf;
    u8 *dst = nvme_iobuf;
    u32 bytes = count * nvme_ctrl.lba_size;
    for (u32 i = 0; i < bytes; i++) dst[i] = src[i];

    nvme_sqe_t cmd;
    for (u32 i = 0; i < sizeof(cmd); i++) ((u8*)&cmd)[i] = 0;
    cmd.opc   = NVME_IO_WRITE;
    cmd.nsid  = 1;
    cmd.prp1  = (u64)(u32)nvme_iobuf;
    cmd.prp2  = (count > (NVME_PAGE_SIZE / nvme_ctrl.lba_size))
                ? (u64)(u32)(nvme_iobuf + NVME_PAGE_SIZE) : 0;
    cmd.cdw10 = (u32)(slba & 0xFFFFFFFF);
    cmd.cdw11 = (u32)(slba >> 32);
    cmd.cdw12 = count - 1;

    u32 tail = nvme_ctrl.iosq_tail;
    cmd.cid = ++nvme_ctrl.cid_counter;
    nvme_iosq[tail] = cmd;
    tail = (tail + 1) % NVME_IO_QUEUE_DEPTH;
    nvme_ctrl.iosq_tail = tail;
    nvme_sq_doorbell(1, tail);

    return nvme_io_wait(cmd.cid);
}

/* ===== PCI: поиск NVMe контроллера ===== */
/* NVMe: class=0x01, subclass=0x08, prog_if=0x02 */

static u32 pci_read(u8 bus, u8 dev, u8 func, u8 off) {
    u32 addr = 0x80000000 | ((u32)bus<<16) | ((u32)dev<<11) | ((u32)func<<8) | (off & 0xFC);
    outl(0xCF8, addr);
    return inl(0xCFC);
}

static void pci_write(u8 bus, u8 dev, u8 func, u8 off, u32 val) {
    u32 addr = 0x80000000 | ((u32)bus<<16) | ((u32)dev<<11) | ((u32)func<<8) | (off & 0xFC);
    outl(0xCF8, addr);
    outl(0xCFC, val);
}

static bool nvme_pci_find(u8 *out_bus, u8 *out_dev, u8 *out_func) {
    for (u16 bus = 0; bus < 256; bus++) {
        for (u8 dev = 0; dev < 32; dev++) {
            for (u8 func = 0; func < 8; func++) {
                u32 v = pci_read(bus, dev, func, 0);
                if ((v & 0xFFFF) == 0xFFFF) {
                    if (func == 0) break;
                    continue;
                }
                u32 cls = pci_read(bus, dev, func, 8);
                u8 cc  = (cls >> 24) & 0xFF;
                u8 sc  = (cls >> 16) & 0xFF;
                u8 pi  = (cls >>  8) & 0xFF;
                if (cc == 0x01 && sc == 0x08 && pi == 0x02) {
                    *out_bus  = (u8)bus;
                    *out_dev  = dev;
                    *out_func = func;
                    return true;
                }
            }
        }
    }
    return false;
}

/* ===== Главная функция инициализации ===== */
bool nvme_init(void) {
    u8 bus, dev, func;

    nvme_ctrl.exists      = false;
    nvme_ctrl.initialized = false;

    /* Ищем NVMe в PCI */
    if (!nvme_pci_find(&bus, &dev, &func)) return false;

    /* Читаем BAR0 (MMIO base) */
    u32 bar0 = pci_read(bus, dev, func, 0x10);
    if (bar0 & 1) return false; /* I/O space BAR — не для NVMe */

    u64 mmio_base64;
    if ((bar0 & 0x6) == 0x4) {
        /* 64-bit Memory BAR — читаем обе половины */
        u32 bar1 = pci_read(bus, dev, func, 0x14);
        mmio_base64 = ((u64)bar1 << 32) | (bar0 & 0xFFFFFFF0ULL);
    } else {
        /* 32-bit Memory BAR */
        mmio_base64 = (u64)(bar0 & 0xFFFFFFF0);
    }

    if (!mmio_base64) return false;

    /* Включаем Bus Mastering + Memory Space (если не включены) */
    u32 cmd = pci_read(bus, dev, func, 0x04);
    if (!(cmd & 0x06)) {
        cmd |= 0x06;
        pci_write(bus, dev, func, 0x04, cmd);
    }

    /* В 64-bit ядре можно использовать полный адрес напрямую */
    nvme_ctrl.bar = (volatile u8*)mmio_base64;

    /* Версия */
    nvme_ctrl.version = nvme_read32(NVME_REG_VS);

    /* Шаг 1: Отключаем контроллер (CC.EN=0) */
    u32 cc = nvme_read32(NVME_REG_CC);
    if (cc & NVME_CC_EN) {
        nvme_write32(NVME_REG_CC, cc & ~NVME_CC_EN);
        if (!nvme_wait_not_rdy(500)) return false;
    }

    /* Шаг 2: Очищаем очереди */
    for (u32 i = 0; i < sizeof(nvme_asq); i++) ((u8*)nvme_asq)[i] = 0;
    for (u32 i = 0; i < sizeof(nvme_acq); i++) ((u8*)nvme_acq)[i] = 0;
    for (u32 i = 0; i < sizeof(nvme_iosq); i++) ((u8*)nvme_iosq)[i] = 0;
    for (u32 i = 0; i < sizeof(nvme_iocq); i++) ((u8*)nvme_iocq)[i] = 0;

    nvme_ctrl.asq_tail   = 0;
    nvme_ctrl.acq_head   = 0;
    nvme_ctrl.asq_phase  = 1;
    nvme_ctrl.iosq_tail  = 0;
    nvme_ctrl.iocq_head  = 0;
    nvme_ctrl.iocq_phase = 1;
    nvme_ctrl.cid_counter = 0;

    /* Шаг 3: Задаём Admin Queue Attributes */
    nvme_write32(NVME_REG_AQA,
        (NVME_ADMIN_QUEUE_DEPTH - 1) |        /* ASQS */
        ((NVME_ADMIN_QUEUE_DEPTH - 1) << 16)); /* ACQS */

    /* Шаг 4: Адреса очередей */
    nvme_write64(NVME_REG_ASQ, (u64)(u32)nvme_asq);
    nvme_write64(NVME_REG_ACQ, (u64)(u32)nvme_acq);

    /* Шаг 5: Включаем контроллер */
    nvme_write32(NVME_REG_CC,
        NVME_CC_EN      |
        NVME_CC_CSS_NVM |
        NVME_CC_MPS_4K  |
        NVME_CC_AMS_RR  |
        NVME_CC_IOSQES  |
        NVME_CC_IOCQES);

    /* Шаг 6: Ждём готовности */
    if (!nvme_wait_csts_rdy(5000)) {
        /* Читаем CSTS для диагностики */
        u32 csts = nvme_read32(NVME_REG_CSTS);
        if (csts & NVME_CSTS_CFS)
            ; /* [NVMe] Controller Fatal Status! — диагностика через serial */
        return false;
    }

    /* Шаг 7: Identify Controller */
    if (!nvme_identify_controller()) return false;

    /* Копируем Model Number (40 char, big-endian pairs) */
    for (u32 i = 0; i < 20; i++) {
        nvme_ctrl.model[i*2]   = nvme_id_ctrl.mn[i*2];
        nvme_ctrl.model[i*2+1] = nvme_id_ctrl.mn[i*2+1];
    }
    nvme_ctrl.model[40] = '\0';

    /* Serial Number */
    for (u32 i = 0; i < 10; i++) {
        nvme_ctrl.serial[i*2]   = nvme_id_ctrl.sn[i*2];
        nvme_ctrl.serial[i*2+1] = nvme_id_ctrl.sn[i*2+1];
    }
    nvme_ctrl.serial[20] = '\0';

    /* Шаг 8: Identify Namespace 1 */
    if (!nvme_identify_namespace(1)) return false;

    nvme_ctrl.ns_size = nvme_id_ns.nsze;

    /* LBA Size из flbas */
    u8 flbas = nvme_id_ns.flbas & 0xF;
    u32 lbaf = nvme_id_ns.lbaf[flbas];
    u32 lba_exp = (lbaf >> 16) & 0xFF;
    nvme_ctrl.lba_size = (lba_exp == 0) ? 512 : (1u << lba_exp);
    if (nvme_ctrl.lba_size < 512) nvme_ctrl.lba_size = 512;

    /* Шаг 9: Создаём I/O очереди */
    if (!nvme_create_iocq()) return false;
    if (!nvme_create_iosq()) return false;

    nvme_ctrl.exists      = true;
    nvme_ctrl.initialized = true;

    return true;
}

/* ===== Геттеры ===== */
bool        nvme_exists(void)       { return nvme_ctrl.exists; }
u64         nvme_get_ns_size(void)  { return nvme_ctrl.ns_size; }
u32         nvme_get_lba_size(void) { return nvme_ctrl.lba_size; }
const char* nvme_get_model(void)    { return nvme_ctrl.model; }
const char* nvme_get_serial(void)   { return nvme_ctrl.serial; }
u32         nvme_get_version(void)  { return nvme_ctrl.version; }

/* Размер в МБ */
u32 nvme_get_size_mb(void) {
    if (!nvme_ctrl.exists) return 0;
    u64 bytes = nvme_ctrl.ns_size * nvme_ctrl.lba_size;
    return (u32)(bytes / (1024 * 1024));
}
