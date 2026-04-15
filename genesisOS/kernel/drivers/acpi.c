/*
 * genesisOS - ACPI Driver
 * ACPI драйвер
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"


/* I/O порты */

static int acpi_memcmp(const void *a, const void *b, size_t n){
    const u8 *p=a, *q=b;
    while(n--){ if(*p!=*q) return *p-*q; p++; q++; }
    return 0;
}
#define memcmp acpi_memcmp

// ACPI сигнатуры
#define ACPI_SIG_RSDP  "RSDP"
#define ACPI_SIG_RSDT  "RSDT"
#define ACPI_SIG_XSDT  "XSDT"
#define ACPI_SIG_SSDT  "SSDT"
#define ACPI_SIG_FACP  "FACP"
#define ACPI_SIG_APIC  "APIC"
#define ACPI_SIG_SBST  "SBST"
#define ACPI_SIG_BOOT  "BOOT"
#define ACPI_SIG_DBGP  "DBGP"

// ACPI структуры
typedef struct {
    char signature[8];
    u8 checksum;
    char oem_id[6];
    u8 revision;
    u32 rsdt_address;
    u32 length;
    u64 xsdt_address;
    u8 extended_checksum;
    char reserved[3];
} __attribute__((packed)) rsdp_t;

typedef struct {
    char signature[4];
    u32 length;
    u8 revision;
    u8 checksum;
    char oem_id[6];
    char oem_table_id[8];
    u32 oem_revision;
    u32 creator_id;
    u32 creator_revision;
} __attribute__((packed)) acpi_header_t;

typedef struct {
    u32 firmware_ctrl;
    u32 dsdt;
    u8 reserved0;
    u8 preferred_power_management_profile;
    u16 sci_interrupt;
    u32 smi_command_port;
    u8 acpi_enable;
    u8 acpi_disable;
    u8 s4_bios_req;
    u8 pstate_control;
    u32 pm1a_event_block;
    u32 pm1b_event_block;
    u32 pm1a_control_block;
    u32 pm1b_control_block;
    u32 pm2_control_block;
    u32 pm_timer_block;
    u32 gpe0_block;
    u32 gpe1_block;
    u8 pm1_event_length;
    u8 pm1_control_length;
    u8 pm2_control_length;
    u8 pm_timer_length;
    u8 gpe0_length;
    u8 gpe1_length;
    u8 gpe1_base;
    u8 c_state_control;
    u16 worst_c2_latency;
    u16 worst_c3_latency;
    u16 flush_size;
    u16 flush_stride;
    u8 duty_offset;
    u8 duty_width;
    u8 day_alarm;
    u8 month_alarm;
    u8 century;
    u16 reserved1;
    u32 flags;
} __attribute__((packed)) fadt_t;

// Глобальные переменные
static rsdp_t* rsdp = NULL;
static acpi_header_t* rsdt = NULL;
static acpi_header_t* xsdt = NULL;
static fadt_t* fadt = NULL;
static bool acpi_initialized = false;

// Поиск RSDP в памяти
static rsdp_t* acpi_find_rsdp(void) {
    // Поиск в EBDA
    u32 ebda = (*((u16*)0x40E)) << 4;
    for (u32 addr = ebda; addr < ebda + 1024; addr += 16) {
        if (memcmp((void*)addr, "RSD PTR ", 8) == 0) {
            return (rsdp_t*)addr;
        }
    }
    
    // Поиск в памяти 0xE0000 - 0xFFFFF
    for (u32 addr = 0xE0000; addr < 0xFFFFF; addr += 16) {
        if (memcmp((void*)addr, "RSD PTR ", 8) == 0) {
            return (rsdp_t*)addr;
        }
    }
    
    return NULL;
}

// Проверка контрольной суммы
static bool acpi_checksum(void* addr, u32 length) {
    u8 sum = 0;
    for (u32 i = 0; i < length; i++) {
        sum += ((u8*)addr)[i];
    }
    return sum == 0;
}

// Инициализация ACPI
void acpi_init(void) {
    // Поиск RSDP
    rsdp = acpi_find_rsdp();
    if (rsdp == NULL) {
        acpi_initialized = false;
        return;
    }
    
    // Проверка RSDP
    if (!acpi_checksum(rsdp, rsdp->length < 20 ? 20 : rsdp->length)) {
        acpi_initialized = false;
        return;
    }
    
    // Получение RSDT
    if (rsdp->revision >= 2 && rsdp->xsdt_address != 0) {
        xsdt = (acpi_header_t*)rsdp->xsdt_address;
    }
    rsdt = (acpi_header_t*)rsdp->rsdt_address;
    
    // Поиск FADT в RSDT/XSDT
    if (xsdt != NULL) {
        u32 entries = (xsdt->length - sizeof(acpi_header_t)) / 8;
        for (u32 i = 0; i < entries; i++) {
            u64 entry = *((u64*)((u8*)xsdt + sizeof(acpi_header_t) + i * 8));
            acpi_header_t* header = (acpi_header_t*)entry;
            if (memcmp(header->signature, "FACP", 4) == 0) {
                fadt = (fadt_t*)header;
                break;
            }
        }
    }
    
    acpi_initialized = true;
}

// Выключение системы через ACPI
void acpi_shutdown(void) {
    if (!acpi_initialized || fadt == NULL) {
        return;
    }
    
    // Отправка SLP_TYPa и SLP_EN
    u16 pm1a = fadt->pm1a_control_block;
    if (pm1a != 0) {
        outw(pm1a, 0x0C00);
    }
    
    u16 pm1b = fadt->pm1b_control_block;
    if (pm1b != 0) {
        outw(pm1b, 0x0C00);
    }
}

// Перезагрузка системы
void acpi_reboot(void) {
    if (!acpi_initialized || fadt == NULL) {
        return;
    }
    
    // Использование Reset register
    if (fadt->flags & (1u << 10)) {
        /* ACPI reset через 8042 (клавиатурный контроллер) */
        u8 g;
        for (int i = 0; i < 1000; i++) {
            g = 0x02;
            /* ждём, пока input buffer не пуст */
            while (g & 0x02) {
                __asm__ volatile("inb $0x64,%0":"=a"(g));
            }
        }
        outb(0x64, 0xFE); /* CPU Reset pulse */
    }
}

// Получение состояния ACPI
bool acpi_available(void) {
    return acpi_initialized;
}
