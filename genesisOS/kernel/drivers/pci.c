/*
 * genesisOS - PCI Driver
 * Драйвер PCI шины
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"

// outl removed: genesis.h
// inl removed: genesis.h


// Конфигурационное пространство PCI
#define PCI_CONFIG_ADDRESS 0xCF8
#define PCI_CONFIG_DATA    0xCFC

// Биты конфигурационного адреса
#define PCI_ENABLE_BIT     0x80000000

// PCI классы устройств
#define PCI_CLASS_UNCLASSIFIED      0x00
#define PCI_CLASS_MASS_STORAGE       0x01
#define PCI_CLASS_NETWORK            0x02
#define PCI_CLASS_DISPLAY            0x03
#define PCI_CLASS_MULTIMEDIA         0x04
#define PCI_CLASS_MEMORY             0x05
#define PCI_CLASS_BRIDGE             0x06
#define PCI_CLASS_SIMPLE_COMM        0x07
#define PCI_CLASS_BASE_SYSTEM       0x08
#define PCI_CLASS_INPUT             0x09
#define PCI_CLASS_DOCKING           0x0A
#define PCI_CLASS_PROCESSOR        0x0B
#define PCI_CLASS_SERIAL           0x0C
#define PCI_CLASS_WIRELESS         0x0D
#define PCI_CLASS_I2O              0x0E
#define PCI_CLASS_SATELLITE        0x0F
#define PCI_CLASS_CRYPTO           0x10
#define PCI_CLASS_SIGNAL           0x11

// Структура PCI устройства
typedef struct {
    u8 bus;
    u8 device;
    u8 function;
    u16 vendor_id;
    u16 device_id;
    u8 class_code;
    u8 subclass;
    u8 prog_if;
    u8 header_type;
    u32 bar[6];
} pci_device_t;

// Максимальное количество устройств
#define PCI_MAX_DEVICES 32
static pci_device_t pci_devices[PCI_MAX_DEVICES];
static u32 pci_device_count = 0;
static bool pci_initialized = false;

// Чтение из конфигурационного пространства
u32 pci_read_config(u8 bus, u8 dev, u8 func, u8 offset) {
    u32 address = PCI_ENABLE_BIT | ((u32)bus << 16) | 
                   ((u32)dev << 11) | ((u32)func << 8) | (offset & 0xFC);
    
    outl(PCI_CONFIG_ADDRESS, address);
    return inl(PCI_CONFIG_DATA);
}

// Запись в конфигурационное пространство
void pci_write_config(u8 bus, u8 dev, u8 func, u8 offset, u32 value) {
    u32 address = PCI_ENABLE_BIT | ((u32)bus << 16) | 
                   ((u32)dev << 11) | ((u32)func << 8) | (offset & 0xFC);
    
    outl(PCI_CONFIG_ADDRESS, address);
    outl(PCI_CONFIG_DATA, value);
}

// Проверка наличия устройства
bool pci_device_exists(u8 bus, u8 dev, u8 func) {
    u32 vendor = pci_read_config(bus, dev, func, 0);
    return (vendor & 0xFFFF) != 0xFFFF && (vendor & 0xFFFF) != 0x0000;
}

// Получение BAR регистра
u32 pci_get_bar(pci_device_t* dev, u8 bar_num) {
    if (bar_num > 5 || dev == NULL) return 0;
    return dev->bar[bar_num];
}

// Инициализация PCI
void pci_install(void) {
    pci_device_count = 0;
    pci_initialized = true;
    
    // Сканирование всех шин, устройств, функций
    for (u8 bus = 0; bus < 256; bus++) {
        for (u8 dev = 0; dev < 32; dev++) {
            for (u8 func = 0; func < 8; func++) {
                // Проверка существования устройства
                if (!pci_device_exists(bus, dev, func)) {
                    if (func == 0) break; // Нет функций -> следующее устройство
                    continue;
                }
                
                // Чтение информации об устройстве
                u32 config0 = pci_read_config(bus, dev, func, 0);
                u32 config8 = pci_read_config(bus, dev, func, 8);
                u32 configC = pci_read_config(bus, dev, func, 0x0C);
                
                pci_device_t* dev_ptr = &pci_devices[pci_device_count];
                
                dev_ptr->bus = bus;
                dev_ptr->device = dev;
                dev_ptr->function = func;
                dev_ptr->vendor_id = config0 & 0xFFFF;
                dev_ptr->device_id = (config0 >> 16) & 0xFFFF;
                dev_ptr->class_code = (config8 >> 24) & 0xFF;
                dev_ptr->subclass = (config8 >> 16) & 0xFF;
                dev_ptr->prog_if = (config8 >> 8) & 0xFF;
                dev_ptr->header_type = (configC >> 16) & 0xFF;
                
                // Чтение BAR регистров
                for (int i = 0; i < 6; i++) {
                    dev_ptr->bar[i] = pci_read_config(bus, dev, func, 0x10 + i * 4);
                }
                
                pci_device_count++;
                
                if (pci_device_count >= PCI_MAX_DEVICES) {
                    return;
                }
            }
        }
    }
}

// Получение количества устройств
u32 pci_get_device_count(void) {
    return pci_device_count;
}

// Получение устройства по индексу
pci_device_t* pci_get_device(u32 index) {
    if (index >= pci_device_count) return NULL;
    return &pci_devices[index];
}

// Поиск устройства по классу
pci_device_t* pci_find_by_class(u8 class_code, u8 subclass) {
    for (u32 i = 0; i < pci_device_count; i++) {
        if (pci_devices[i].class_code == class_code &&
            (subclass == 0xFF || pci_devices[i].subclass == subclass)) {
            return &pci_devices[i];
        }
    }
    return NULL;
}

// Поиск устройства по Vendor/Device ID
pci_device_t* pci_find_by_id(u16 vendor_id, u16 device_id) {
    for (u32 i = 0; i < pci_device_count; i++) {
        if (pci_devices[i].vendor_id == vendor_id &&
            pci_devices[i].device_id == device_id) {
            return &pci_devices[i];
        }
    }
    return NULL;
}

void pci_init(void){ pci_install(); }
