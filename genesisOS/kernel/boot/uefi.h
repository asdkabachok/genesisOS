/*
 * genesisOS - UEFI Boot Header
 * Определения для UEFI загрузки
 * Лицензия: MIT
 */

#ifndef _UEFI_H
#define _UEFI_H

#include <stdint.h>

/* ============================================================
   Базовые типы UEFI
   ============================================================ */
typedef void *EFI_HANDLE;
typedef void *EFI_EVENT;
typedef uint64_t EFI_STATUS;
typedef uint64_t EFI_LBA;
typedef uint16_t EFI_DEVICE_PATH;

#define EFI_SUCCESS             0
#define EFI_ERROR              1
#define EFI_LOAD_ERROR         (1 | (2 << 48))
#define EFI_INVALID_PARAMETER  (1 | (3 << 48))
#define EFI_UNSUPPORTED       (1 | (4 << 48))
#define EFI_BAD_BUFFER_SIZE   (1 | (5 << 48))
#define EFI_BUFFER_TOO_SMALL  (1 | (6 << 48))
#define EFI_NOT_READY         (1 | (8 << 48))
#define EFI_TIMEOUT           (1 | (9 << 48))
#define EFI_NOT_FOUND         (1 | (14 << 48))

typedef struct {
    uint32_t Data1;
    uint16_t Data2;
    uint16_t Data3;
    uint8_t  Data4[8];
} EFI_GUID;

typedef enum {
    EFI_MEMORY_TYPE_UNDEFINED = 0,
    EFI_RESERVED_MEMORY_TYPE,
    EfiLoaderCode,
    EfiLoaderData,
    EfiBootServicesCode,
    EfiBootServicesData,
    EfiRuntimeServicesCode,
    EfiRuntimeServicesData,
    EfiConventionalMemory,
    EfiUnusableMemory,
    EfiACPIReclaimMemory,
    EfiACPIMemoryNVS,
    EfiMemoryMappedIO,
    EfiMemoryMappedIOPortSpace,
    EfiPalCode,
    EfiPersistentMemory,
    EFI_MEMORY_TYPE_MAX
} EFI_MEMORY_TYPE;

typedef struct {
    uint32_t Type;
    uint64_t PhysicalStart;
    uint64_t VirtualStart;
    uint64_t NumberOfPages;
    uint64_t Attribute;
} EFI_MEMORY_DESCRIPTOR;

typedef struct {
    uint16_t Year;
    uint16_t Month;
    uint16_t Day;
    uint16_t Hour;
    uint16_t Minute;
    uint16_t Second;
    uint16_t Nanosecond;
    int16_t  TimeZone;
    uint8_t  Daylight;
    uint8_t  Padding;
} EFI_TIME;

typedef struct {
    uint32_t Version;
    uint32_t Length;
    void *RuntimeServices;
    void *BootServices;
    void *NumberOfTableEntries;
    void *ConfigurationTable;
} EFI_SYSTEM_TABLE;

/* ============================================================
   EFI Boot Services
   ============================================================ */
typedef struct {
    uint64_t Revision;
    uint64_t (*AllocatePool)(EFI_MEMORY_TYPE PoolType, uint64_t Size, void **Buffer);
    uint64_t (*FreePool)(void *Buffer);
    uint64_t (*CreateEvent)(uint32_t Type, uint64_t NotifyTpl, void *NotifyFunction, void *NotifyContext, EFI_EVENT *Event);
    uint64_t (*SetTimer)(EFI_EVENT Timer, uint64_t TriggerType, uint64_t TriggerTime);
    uint64_t (*WaitForEvent)(uint64_t NumberOfEvents, EFI_EVENT *Event, uint64_t *Index);
    uint64_t (*SignalEvent)(EFI_EVENT Event);
    uint64_t (*CloseEvent)(EFI_EVENT Event);
    uint64_t (*CheckEvent)(EFI_EVENT Event);
    uint64_t (*InstallProtocolInterface)(EFI_HANDLE *Handle, EFI_GUID *Protocol, void *Interface);
    uint64_t (*ReinstallProtocolInterface)(EFI_HANDLE Handle, EFI_GUID *Protocol, void *OldInterface, void *NewInterface);
    uint64_t (*UninstallProtocolInterface)(EFI_HANDLE Handle, EFI_GUID *Protocol, void *Interface);
    uint64_t (*HandleProtocol)(EFI_HANDLE Handle, EFI_GUID *Protocol, void **Interface);
    void *Reserved;
    uint64_t (*RegisterProtocolNotify)(EFI_GUID *Protocol, EFI_EVENT Event, void **Registration);
    uint64_t (*LocateHandle)(uint64_t SearchType, EFI_GUID *Protocol, void *SearchKey, uint64_t *BufferSize, EFI_HANDLE *Buffer);
    uint64_t (*LocateDevicePath)(EFI_GUID *Protocol, EFI_DEVICE_PATH **DevicePath, EFI_HANDLE *Device);
    uint64_t (*InstallConfigurationTable)(void *Guid, void *Table);
    uint64_t (*LoadImage)(bool BootPolicy, EFI_HANDLE ParentImageHandle, EFI_DEVICE_PATH *DevicePath, void *SourceBuffer, uint64_t SourceSize, EFI_HANDLE *ImageHandle);
    uint64_t (*StartImage)(EFI_HANDLE ImageHandle, uint64_t *ExitDataSize, uint16_t **ExitData);
    uint64_t (*Exit)(EFI_HANDLE ImageHandle, EFI_STATUS ExitStatus, uint64_t ExitDataSize, uint16_t *ExitData);
    uint64_t (*UnloadImage)(EFI_HANDLE ImageHandle);
    uint64_t (*ExitBootServices)(EFI_HANDLE ImageHandle, uint64_t MapKey);
} EFI_BOOT_SERVICES;

/* ============================================================
   EFI Runtime Services
   ============================================================ */
typedef struct {
    uint64_t Revision;
    uint64_t (*GetTime)(EFI_TIME *Time, void *Capabilities);
    uint64_t (*SetTime)(EFI_TIME *Time);
    uint64_t (*GetWakeupTime)(bool *Enabled, bool *Pending, EFI_TIME *Time);
    uint64_t (*SetWakeupTime)(bool Enable, EFI_TIME *Time);
    uint64_t (*SetVirtualAddressMap)(uint64_t MemoryMapSize, uint64_t DescriptorSize, uint32_t DescriptorVersion, EFI_MEMORY_DESCRIPTOR *VirtualMap);
    void *ConvertPointer;
    uint64_t (*GetVariable)(uint16_t *VariableName, EFI_GUID *VendorGuid, uint32_t *Attributes, uint64_t *DataSize, void *Data);
    uint64_t (*SetVariable)(uint16_t *VariableName, EFI_GUID *VendorGuid, uint32_t Attributes, uint64_t DataSize, void *Data);
    uint64_t (*GetNextVariableName)(uint64_t *VariableNameSize, uint16_t *VariableName, EFI_GUID *VendorGuid);
    uint64_t (*QueryVariableInfo)(uint32_t Attributes, uint64_t *MaximumVariableStorageSize, uint64_t *RemainingVariableStorageSize, uint64_t *MaximumVariableSize);
} EFI_RUNTIME_SERVICES;

/* ============================================================
   Протоколы UEFI
   ============================================================ */
#define EFI_LOADED_IMAGE_PROTOCOL_GUID \
    { 0x5b1b31a1, 0x9562, 0x11d2, { 0x8e, 0x3f, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } }

#define EFI_DEVICE_PATH_PROTOCOL_GUID \
    { 0x09576e91, 0x6d3f, 0x11d2, { 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } }

#define EFI_FILE_INFO_ID \
    { 0x09576e92, 0x6d3f, 0x11d2, { 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } }

typedef struct {
    uint64_t Revision;
    uint64_t (*Read)(void *This, void *Buffer, uint64_t BufferSize);
    uint64_t (*Write)(void *This, uint64_t BufferSize, void *Buffer);
    uint64_t (*GetPosition)(void *This, uint64_t *Position);
    uint64_t (*SetPosition)(void *This, uint64_t Position);
    uint64_t (*GetInfo)(void *This, EFI_GUID *InformationType, uint64_t *BufferSize, void *Buffer);
    uint64_t (*SetInfo)(void *This, EFI_GUID *InformationType, uint64_t BufferSize, void *Buffer);
    uint64_t (*Flush)(void *This);
} EFI_FILE_PROTOCOL;

typedef struct {
    uint64_t Revision;
    uint64_t (*Open)(void *This, EFI_FILE_PROTOCOL **NewHandle, uint16_t *FileName, uint64_t OpenMode, uint64_t Attributes);
    uint64_t (*Close)(void *This);
    uint64_t (*Delete)(void *This);
    uint64_t (*Read)(void *This, uint64_t *BufferSize, void *Buffer);
    uint64_t (*Write)(void *This, uint64_t *BufferSize, void *Buffer);
    uint64_t (*GetPosition)(void *This, uint64_t *Position);
    uint64_t (*SetPosition)(void *This, uint64_t Position);
    uint64_t (*GetInfo)(void *This, EFI_GUID *InformationType, uint64_t *BufferSize, void *Buffer);
    uint64_t (*SetInfo)(void *This, EFI_GUID *InformationType, uint64_t BufferSize, void *Buffer);
    uint64_t (*Flush)(void *This);
} EFI_FILE_IO_INTERFACE;

typedef struct {
    uint64_t Revision;
    uint64_t (*OpenVolume)(void *This, EFI_FILE_IO_INTERFACE **Root);
} EFI_SIMPLE_FILE_SYSTEM_PROTOCOL;

/* ============================================================
   Графический вывод UEFI
   ============================================================ */
#define EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID \
    { 0x1e566912, 0x2d17, 0x4e49, { 0x9f, 0xd0, 0x00, 0x8c, 0x01, 0x00, 0x00, 0x00 } }

typedef enum {
    PixelRedGreenBlueReserved8,
    PixelBlueGreenRedReserved8,
    PixelBitMask,
    PixelBltOnly,
    PixelFormatMax
} EFI_GRAPHICS_PIXEL_FORMAT;

typedef struct {
    uint32_t RedMask;
    uint32_t GreenMask;
    uint32_t BlueMask;
    uint32_t ReservedMask;
} EFI_GRAPHICS_OUTPUT_BLT_PIXEL;

typedef struct {
    uint32_t Version;
    uint32_t Width;
    uint32_t Height;
    EFI_GRAPHICS_PIXEL_FORMAT PixelFormat;
    EFI_GRAPHICS_OUTPUT_BLT_PIXEL *PixelInformation;
    uint32_t PixelsPerScanLine;
} EFI_GRAPHICS_OUTPUT_MODE_INFORMATION;

typedef struct {
    uint64_t Revision;
    uint64_t (*QueryMode)(void *This, uint32_t ModeNumber, uint64_t *SizeOfInfo, EFI_GRAPHICS_OUTPUT_MODE_INFORMATION **Info);
    uint64_t (*SetMode)(void *This, uint32_t ModeNumber);
    uint64_t (*Blt)(void *This, EFI_GRAPHICS_OUTPUT_BLT_PIXEL *BltBuffer, uint64_t BltOperation, uint64_t SourceX, uint64_t SourceY, uint64_t DestinationX, uint64_t DestinationY, uint64_t Width, uint64_t Height, uint64_t Delta);
} EFI_GRAPHICS_OUTPUT_PROTOCOL;

/* ============================================================
   Константы
   ============================================================ */
#define EFI_PAGE_SIZE          4096
#define EFI_PAGE_MASK          (EFI_PAGE_SIZE - 1)
#define EFI_ALLOC_ALIGNMENT    16

#define EFI_TIMER_PERIOD_SECONDS(t)    ((t) * 10000000)
#define EFI_TIMER_PERIOD_MILLISECONDS(t)   ((t) * 10000)
#define EFI_TIMER_PERIOD_MICROSECONDS(t)   ((t) * 10)

#endif /* _UEFI_H */
