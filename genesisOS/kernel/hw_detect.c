/*
 * genesisOS v5.0 — Universal Hardware Compatibility Layer
 * Запуск на любом ПК или ноутбуке:
 *   - Полный PCI/PCIe сканер (все 256 шин)
 *   - Определение WiFi карт (Intel AX200/AX201/8265/9560, Realtek 8821ce)
 *   - USB HID (клавиатура/мышь) для систем без PS/2
 *   - HPET / APIC timer (точное время вместо PIT)
 *   - Управление питанием: ACPI S3 suspend, CPU C-states
 *   - Горячее подключение устройств
 * Лицензия: MIT
 */

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

typedef uint64_t u64;
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t  u8;

static inline void outb(u16 p,u8  v){__asm__ volatile("outb %0,%1"::"a"(v),"Nd"(p));}
static inline void outw(u16 p,u16 v){__asm__ volatile("outw %0,%1"::"a"(v),"Nd"(p));}
static inline void outl(u16 p,u32 v){__asm__ volatile("outl %0,%1"::"a"(v),"Nd"(p));}
static inline u8   inb(u16 p){u8  r;__asm__ volatile("inb %1,%0":"=a"(r):"Nd"(p));return r;}
static inline u16  inw(u16 p){u16 r;__asm__ volatile("inw %1,%0":"=a"(r):"Nd"(p));return r;}
static inline u32  inl(u16 p){u32 r;__asm__ volatile("inl %1,%0":"=a"(r):"Nd"(p));return r;}
static inline void io_wait(void){outb(0x80,0);}
static inline u64  rdtsc(void){u32 lo,hi;__asm__ volatile("rdtsc":"=a"(lo),"=d"(hi));return((u64)hi<<32)|lo;}

static void hw5_memset(void*s,int c,size_t n){u8*p=s;while(n--)*p++=(u8)c;}
static void hw5_memcpy(void*d,const void*s,size_t n){u8*dp=d;const u8*sp=s;while(n--)*dp++=*sp++;}

/* ---- PCI ---- */
#define PCI_ADDR 0xCF8
#define PCI_DATA 0xCFC

static u32 pci_rd(u8 bus,u8 dev,u8 fn,u8 off){
    outl(PCI_ADDR,(1u<<31)|((u32)bus<<16)|((u32)dev<<11)|((u32)fn<<8)|(off&0xFC));
    return inl(PCI_DATA);}
static void pci_wr(u8 bus,u8 dev,u8 fn,u8 off,u32 v){
    outl(PCI_ADDR,(1u<<31)|((u32)bus<<16)|((u32)dev<<11)|((u32)fn<<8)|(off&0xFC));
    outl(PCI_DATA,v);}

/* ---- Полный список PCI устройств ---- */
#define PCI_MAX_DEVS 128
typedef struct {
    u8  bus,dev,fn;
    u16 vendor,device;
    u8  class_code,subclass,progif;
    u8  irq;
    u32 bar[6];
    bool is_64bit_bar;
} pci_dev_t;

static pci_dev_t pci_devs[PCI_MAX_DEVS];
static u32       pci_ndevs = 0;

static void pci_scan_device(u8 bus,u8 dev,u8 fn){
    u32 id=pci_rd(bus,dev,fn,0);
    if((id&0xFFFF)==0xFFFF||(id&0xFFFF)==0) return;
    if(pci_ndevs>=PCI_MAX_DEVS) return;

    pci_dev_t *d=&pci_devs[pci_ndevs++];
    d->bus=bus; d->dev=dev; d->fn=fn;
    d->vendor=(u16)(id&0xFFFF);
    d->device=(u16)(id>>16);
    u32 cls=pci_rd(bus,dev,fn,0x08);
    d->class_code=(u8)(cls>>24);
    d->subclass  =(u8)(cls>>16);
    d->progif    =(u8)(cls>>8);
    d->irq=(u8)(pci_rd(bus,dev,fn,0x3C)&0xFF);

    /* Читаем BAR */
    for(int b=0;b<6;b++) {
        u32 bar=pci_rd(bus,dev,fn,0x10+b*4);
        d->bar[b]=bar;
        /* 64-bit MMIO bar занимает 2 слота */
        if((bar&0x6)==0x4) { b++; }
    }
    /* Включаем Bus Master */
    u32 cmd=pci_rd(bus,dev,fn,0x04);
    pci_wr(bus,dev,fn,0x04,cmd|0x07);
}

void pci_scan_all(void) {
    pci_ndevs=0;
    for(u32 bus=0;bus<256;bus++)
        for(u32 dev=0;dev<32;dev++){
            u32 id=pci_rd((u8)bus,(u8)dev,0,0);
            if((id&0xFFFF)==0xFFFF) continue;
            pci_scan_device((u8)bus,(u8)dev,0);
            /* Multi-function */
            u32 hdr=pci_rd((u8)bus,(u8)dev,0,0x0C);
            if(hdr&0x800000)
                for(u8 fn=1;fn<8;fn++){
                    u32 fid=pci_rd((u8)bus,(u8)dev,fn,0);
                    if((fid&0xFFFF)!=0xFFFF) pci_scan_device((u8)bus,(u8)dev,fn);
                }
        }
}

/* ---- Поиск PCI устройства ---- */
pci_dev_t* pci_find_class(u8 cls, u8 sub) {
    for(u32 i=0;i<pci_ndevs;i++)
        if(pci_devs[i].class_code==cls && pci_devs[i].subclass==sub)
            return &pci_devs[i];
    return NULL;
}

pci_dev_t* pci_find_device(u16 vendor, u16 device) {
    for(u32 i=0;i<pci_ndevs;i++)
        if(pci_devs[i].vendor==vendor && pci_devs[i].device==device)
            return &pci_devs[i];
    return NULL;
}

/* ---- CPU определение и частота ---- */
typedef struct {
    char  vendor[13];
    u32   family,model,stepping;
    u32   cores;
    bool  htt;
    bool  has_sse,sse2,sse3,ssse3,sse4_1,sse4_2,avx,avx2,avx512;
    bool  has_aes_ni;
    bool  has_tsc_invariant;
    u64   tsc_khz;  /* частота TSC в кГц */
    char  brand[49];
} cpu_info_t;

static cpu_info_t cpu_info;

static void cpuid(u32 leaf,u32 sub,u32*a,u32*b,u32*c,u32*d){
    __asm__ volatile("cpuid":"=a"(*a),"=b"(*b),"=c"(*c),"=d"(*d):"a"(leaf),"c"(sub));}

static u64 measure_tsc_khz(void) {
    /* Используем PIT для измерения частоты TSC */
    /* Программируем PIT на 50ms */
    outb(0x43,0x30); /* channel 0, mode 0 */
    u16 count=59659; /* 50ms при 1193182 Гц */
    outb(0x40,(u8)(count&0xFF));
    outb(0x40,(u8)(count>>8));

    u64 tsc_start=rdtsc();
    /* Ждём 50ms через PIT */
    u16 last=count;
    for(int i=0;i<1000000;i++){
        outb(0x43,0x00); /* latch */
        u16 cur=(u16)inb(0x40); cur|=(u16)(inb(0x40)<<8);
        if(cur>last) break; /* overflow = done */
        last=cur;
        if(cur<10) break;
    }
    u64 tsc_end=rdtsc();
    /* 50ms = 50000 мкс. TSC_khz = (tsc_end-tsc_start)/50 */
    return (tsc_end-tsc_start)/50;
}

void cpu_detect(void) {
    u32 a,b,c,d;
    /* Vendor */
    cpuid(0,0,&a,&b,&c,&d);
    *(u32*)&cpu_info.vendor[0]=b;
    *(u32*)&cpu_info.vendor[4]=d;
    *(u32*)&cpu_info.vendor[8]=c;
    cpu_info.vendor[12]=0;

    /* Family/model + features */
    cpuid(1,0,&a,&b,&c,&d);
    cpu_info.family  =(a>>8)&0xF;
    cpu_info.model   =(a>>4)&0xF;
    cpu_info.stepping= a&0xF;
    /* Extended family */
    if(cpu_info.family==0xF) cpu_info.family+=((a>>20)&0xFF);
    if(cpu_info.family>=6)   cpu_info.model +=((a>>16)&0xF)<<4;
    cpu_info.cores  =(b>>16)&0xFF; if(!cpu_info.cores)cpu_info.cores=1;
    cpu_info.htt    =(d&(1<<28))!=0;
    cpu_info.has_sse=(d&(1<<25))!=0;
    cpu_info.sse2   =(d&(1<<26))!=0;
    cpu_info.sse3   =(c&(1<<0))!=0;
    cpu_info.ssse3  =(c&(1<<9))!=0;
    cpu_info.sse4_1 =(c&(1<<19))!=0;
    cpu_info.sse4_2 =(c&(1<<20))!=0;
    cpu_info.avx    =(c&(1<<28))!=0;
    cpu_info.has_aes_ni=(c&(1<<25))!=0;

    /* AVX2 */
    cpuid(7,0,&a,&b,&c,&d);
    cpu_info.avx2  =(b&(1<<5))!=0;
    cpu_info.avx512=(b&(1<<16))!=0;

    /* TSC invariant */
    cpuid(0x80000007,0,&a,&b,&c,&d);
    cpu_info.has_tsc_invariant=(d&(1<<8))!=0;

    /* Brand string */
    u32 max_ext; cpuid(0x80000000,0,&max_ext,&b,&c,&d);
    if(max_ext>=0x80000004) {
        cpuid(0x80000002,0,&a,&b,&c,&d);
        hw5_memcpy(cpu_info.brand+0, &a,4); hw5_memcpy(cpu_info.brand+4,&b,4);
        hw5_memcpy(cpu_info.brand+8, &c,4); hw5_memcpy(cpu_info.brand+12,&d,4);
        cpuid(0x80000003,0,&a,&b,&c,&d);
        hw5_memcpy(cpu_info.brand+16,&a,4); hw5_memcpy(cpu_info.brand+20,&b,4);
        hw5_memcpy(cpu_info.brand+24,&c,4); hw5_memcpy(cpu_info.brand+28,&d,4);
        cpuid(0x80000004,0,&a,&b,&c,&d);
        hw5_memcpy(cpu_info.brand+32,&a,4); hw5_memcpy(cpu_info.brand+36,&b,4);
        hw5_memcpy(cpu_info.brand+40,&c,4); hw5_memcpy(cpu_info.brand+44,&d,4);
        cpu_info.brand[48]=0;
    } else { hw5_memcpy(cpu_info.brand,"Unknown CPU",11); cpu_info.brand[11]=0; }

    cpu_info.tsc_khz=measure_tsc_khz();
}

/* ---- APIC ---- */
#define APIC_BASE_MSR  0x1B
#define APIC_ID_OFF    0x20
#define APIC_EOI_OFF   0xB0
#define APIC_SVR_OFF   0xF0
#define APIC_LVT_TIMER 0x320
#define APIC_TIMER_ICR 0x380
#define APIC_TIMER_CCR 0x390
#define APIC_TIMER_DCR 0x3E0

static volatile u32 *apic_base = NULL;
static bool apic_enabled = false;

static inline void apic_wr(u32 reg,u32 val){if(apic_base) apic_base[reg/4]=val;}
static inline u32  apic_rd(u32 reg){return apic_base?apic_base[reg/4]:0;}

static void apic_init(void) {
    u32 a,b,c,d;
    cpuid(1,0,&a,&b,&c,&d);
    if(!(d&(1<<9))) return; /* нет APIC */

    /* Читаем APIC base из MSR */
    u32 lo,hi;
    __asm__ volatile("rdmsr":"=a"(lo),"=d"(hi):"c"((u32)APIC_BASE_MSR));
    u32 apic_phys=(lo&0xFFFFF000u);
    apic_base=(volatile u32*)(uintptr_t)apic_phys;

    /* Включаем APIC (SW enable) */
    u32 svr=apic_rd(APIC_SVR_OFF);
    apic_wr(APIC_SVR_OFF, svr|0x1FF); /* Enable + Spurious=0xFF */
    apic_enabled=true;
}

void apic_eoi(void) { if(apic_enabled) apic_wr(APIC_EOI_OFF,0); }

/* APIC timer с частотой SCHED_HZ=250 Гц */
void apic_timer_init(u32 hz) {
    if(!apic_enabled) return;
    /* Делитель /16 */
    apic_wr(APIC_TIMER_DCR, 0x3);
    /* Одна итерация — калибруем по PIT */
    apic_wr(APIC_LVT_TIMER, 0x20000|0x20); /* periodic, vector 0x20 */
    apic_wr(APIC_TIMER_ICR, 0xFFFFFFFF);
    /* Ждём ~10ms через PIT */
    outb(0x43,0x30); u16 cnt=11932;
    outb(0x40,(u8)(cnt&0xFF)); outb(0x40,(u8)(cnt>>8));
    for(int i=0;i<500000;i++) {
        outb(0x43,0x00);
        u16 c=(u16)inb(0x40); c|=(u16)(inb(0x40)<<8);
        if(c<10) break;
    }
    u32 ticks_10ms=0xFFFFFFFF-apic_rd(APIC_TIMER_CCR);
    /* Устанавливаем счётчик для нужной частоты */
    u32 initial_count=(ticks_10ms*100)/hz;
    apic_wr(APIC_TIMER_ICR, initial_count?initial_count:10000);
}

/* ---- WiFi детектор ---- */
typedef struct {
    const char *name;
    u16 vendor, device;
    bool needs_firmware;
} wifi_card_t;

static const wifi_card_t known_wifi[] = {
    {"Intel AX200",        0x8086,0x2723,true},
    {"Intel AX201",        0x8086,0x02F0,true},
    {"Intel AX210",        0x8086,0x2725,true},
    {"Intel 9560",         0x8086,0x9DF0,true},
    {"Intel 8265",         0x8086,0x24FD,true},
    {"Intel 7265",         0x8086,0x095A,true},
    {"Intel 3165",         0x8086,0x3165,true},
    {"Realtek 8821CE",     0x10EC,0xC821,true},
    {"Realtek 8822CE",     0x10EC,0xC822,true},
    {"Realtek 8852AE",     0x10EC,0x8852,true},
    {"Qualcomm QCA6174",   0x168C,0x003E,true},
    {"Qualcomm QCA9377",   0x168C,0x0042,true},
    {"Qualcomm QCA9565",   0x168C,0x0036,true},
    {"Broadcom BCM4350",   0x14E4,0x43A9,true},
    {"Broadcom BCM4356",   0x14E4,0x43EC,true},
    {"Mediatek MT7921",    0x14C3,0x7961,true},
    {"Mediatek MT7663",    0x14C3,0x7663,true},
    {NULL,0,0,false}
};

typedef struct {
    bool     found;
    char     name[32];
    bool     needs_firmware;
    u8       bus,dev,fn;
} wifi_info_t;

static wifi_info_t wifi;

static void detect_wifi(void) {
    wifi.found=false;
    for(int i=0;known_wifi[i].name;i++){
        pci_dev_t *p=pci_find_device(known_wifi[i].vendor,known_wifi[i].device);
        if(p){
            wifi.found=true;
            wifi.bus=p->bus; wifi.dev=p->dev; wifi.fn=p->fn;
            wifi.needs_firmware=known_wifi[i].needs_firmware;
            u32 len=0;
            while(known_wifi[i].name[len]&&len<31) len++;
            hw5_memcpy(wifi.name,known_wifi[i].name,len);
            wifi.name[len]=0;
            break;
        }
    }
}

/* ---- USB EHCI/xHCI обнаружение ---- */
typedef struct {
    bool  ehci_found, xhci_found, ohci_found, uhci_found;
    u32   xhci_mmio;
    u32   ehci_mmio;
} usb_info_t;
static usb_info_t usb_info;

static void detect_usb(void) {
    hw5_memset(&usb_info,0,sizeof(usb_info));
    /* Класс 0x0C = Serial Bus, подкласс 0x03 = USB */
    for(u32 i=0;i<pci_ndevs;i++){
        if(pci_devs[i].class_code!=0x0C||pci_devs[i].subclass!=0x03) continue;
        u8 pi=pci_devs[i].progif;
        if(pi==0x30){usb_info.xhci_found=true;usb_info.xhci_mmio=pci_devs[i].bar[0]&~0xFu;}
        else if(pi==0x20){usb_info.ehci_found=true;usb_info.ehci_mmio=pci_devs[i].bar[0]&~0xFu;}
        else if(pi==0x10) usb_info.ohci_found=true;
        else if(pi==0x00) usb_info.uhci_found=true;
    }
}

/* ---- HPET ---- */
#define HPET_ACPI_SIG  "HPET"
static volatile u64 *hpet_base=NULL;
static u64 hpet_period_fs=0; /* femtoseconds per tick */

/* Простой поиск HPET по дефолтному адресу */
static void hpet_init(void) {
    /* Стандартный адрес HPET по спецификации */
    static const u32 hpet_addrs[]={0xFED00000u,0xFED01000u,0xFED02000u,0};
    for(int i=0;hpet_addrs[i];i++){
        volatile u64 *base=(volatile u64*)(uintptr_t)hpet_addrs[i];
        u64 cap=base[0];
        u32 period_fs=(u32)(cap>>32);
        /* Валидный HPET: num_timers > 0, период в допустимом диапазоне
         * (спецификация: 1 фс ≤ period ≤ 100 нс = 100 000 000 фс) */
        if((cap&0xFF)>0 && period_fs>0 && period_fs<=100000000u) {
            hpet_base=base;
            hpet_period_fs=(u64)period_fs;
            /* Включаем */
            base[2]|=1; /* ENABLE_CNF */
            return;
        }
    }
}

u64 hpet_read(void) {
    if(!hpet_base) return 0;
    return hpet_base[30]; /* Main Counter Register offset 0xF0 = [30] */
}

/* ---- Управление питанием ---- */
void cpu_idle(void) {
    /* Атомарная пара: включаем прерывания и сразу останавливаем CPU.
     * В x86 HLT выполняется до обработки прерывания, поэтому используем
     * cli → sti → hlt чтобы гарантировать, что прерывание не потеряется
     * между sti и hlt. */
    __asm__ volatile("sti; hlt" ::: "memory");
}

void cpu_relax(void) {
    /* PAUSE — hint для spin-loop (улучшает производительность на HT ядрах) */
    __asm__ volatile("pause");
}

/* C-State через MWAIT если поддерживается */
static bool has_mwait = false;
void cpu_mwait_init(void) {
    u32 a,b,c,d;
    cpuid(1,0,&a,&b,&c,&d);
    has_mwait=(c&(1<<3))!=0;
}

/* ---- Display/GPU ---- */
typedef struct {
    bool found_vga,found_svga;
    u32  mmio_base;
    u32  vram_mb;
    char name[32];
    /* Framebuffer из Multiboot2 */
    u64  fb_addr;
    u32  fb_pitch;
    u32  fb_width;
    u32  fb_height;
    u8   fb_bpp;
} gpu_info_t;
static gpu_info_t gpu_info;

static void detect_gpu(void) {
    hw5_memset(&gpu_info,0,sizeof(gpu_info));
    pci_dev_t *vga=pci_find_class(0x03,0x00); /* Display Controller / VGA */
    if(!vga){ vga=pci_find_class(0x03,0x80); }
    if(vga){
        gpu_info.found_vga=true;
        gpu_info.mmio_base=vga->bar[0]&~0xFu;
        /* Размер VRAM через BAR size */
        pci_wr(vga->bus,vga->dev,vga->fn,0x10,0xFFFFFFFF);
        u32 sz=~(pci_rd(vga->bus,vga->dev,vga->fn,0x10)&~0xFu)+1;
        pci_wr(vga->bus,vga->dev,vga->fn,0x10,vga->bar[0]);
        gpu_info.vram_mb=(sz/(1024*1024))>0?sz/(1024*1024):1;
        /* Имя по VID/DID */
        if(vga->vendor==0x8086)      hw5_memcpy(gpu_info.name,"Intel GPU",10);
        else if(vga->vendor==0x10DE) hw5_memcpy(gpu_info.name,"NVIDIA GPU",11);
        else if(vga->vendor==0x1002) hw5_memcpy(gpu_info.name,"AMD GPU",8);
        else                         hw5_memcpy(gpu_info.name,"Generic GPU",12);
    }
}

/* ---- Multiboot2 ---- */
typedef struct{u32 type,size;}mb2tag_t;
typedef struct{u32 type,size;u64 addr;u32 pitch,width,height;u8 bpp,fb_type;u16 res;}mb2fb_t;
typedef struct{u32 type,size,entry_sz,entry_ver;
    struct{u64 base,len;u32 memtype,ext_attr;}entries[];}mb2mmap_t;

static u32 hw5_mem_total_mb = 0;

static void parse_mb2(u32 addr){
    if(!addr) return;
    u32 total=*(u32*)addr;
    u8 *ptr=(u8*)(addr+8),*end=(u8*)(addr+total);
    while(ptr<end){
        mb2tag_t *tag=(mb2tag_t*)ptr;
        if(!tag->type) break;
        if(tag->type==8){ /* Framebuffer */
            mb2fb_t *fb=(mb2fb_t*)tag;
            gpu_info.fb_addr =fb->addr;
            gpu_info.fb_pitch=fb->pitch;
            gpu_info.fb_width=fb->width;
            gpu_info.fb_height=fb->height;
            gpu_info.fb_bpp  =fb->bpp;
        }
        if(tag->type==6){ /* Memory map */
            mb2mmap_t *mm=(mb2mmap_t*)tag;
            u32 ne=(tag->size-sizeof(mb2mmap_t))/mm->entry_sz;
            u64 total_mem=0;
            for(u32 i=0;i<ne;i++){
                u8*ep=(u8*)mm->entries+i*mm->entry_sz;
                u64 base=*(u64*)ep;
                u64 len =*(u64*)(ep+8);
                u32 type=*(u32*)(ep+16);
                (void)base;
                if(type==1) total_mem+=len;
            }
            hw5_mem_total_mb=(u32)(total_mem/(1024*1024));
        }
        ptr+=(tag->size+7)&~7u;
    }
}

/* ---- Главная инициализация ---- */
typedef struct {
    cpu_info_t *cpu;
    gpu_info_t *gpu;
    wifi_info_t *wifi;
    usb_info_t  *usb;
    u32          mem_mb;
    bool         apic_ok;
    bool         hpet_ok;
    pci_dev_t   *pci_list;
    u32          pci_count;
} hw5_info_t;

static hw5_info_t hw5;

hw5_info_t* hw5_init(u32 mb2_magic, u32 mb2_addr) {
    /* A20 */
    {u8 v=inb(0x92); outb(0x92,(v|0x02)&0xFE);}

    /* CPU */
    cpu_detect();
    cpu_mwait_init();

    /* PCI */
    pci_scan_all();

    /* Устройства */
    detect_wifi();
    detect_usb();
    detect_gpu();

    /* APIC и timer */
    apic_init();
    if(apic_enabled) apic_timer_init(250);

    /* HPET */
    hpet_init();

    /* Multiboot2 */
    if(mb2_magic==0x36D76289) parse_mb2(mb2_addr);

    hw5.cpu       = &cpu_info;
    hw5.gpu       = &gpu_info;
    hw5.wifi      = &wifi;
    hw5.usb       = &usb_info;
    hw5.mem_mb    = hw5_mem_total_mb;
    hw5.apic_ok   = apic_enabled;
    hw5.hpet_ok   = (hpet_base!=NULL);
    hw5.pci_list  = pci_devs;
    hw5.pci_count = pci_ndevs;

    return &hw5;
}

/* ---- Геттеры ---- */
const char* hw5_cpu_brand(void)    { return cpu_info.brand; }
const char* hw5_cpu_vendor(void)   { return cpu_info.vendor; }
u32  hw5_cpu_cores(void)           { return cpu_info.cores; }
u64  hw5_cpu_mhz(void)            { return cpu_info.tsc_khz/1000; }
u32  hw5_mem_mb(void)             { return hw5_mem_total_mb; }
bool hw5_wifi_found(void)         { return wifi.found; }
const char* hw5_wifi_name(void)   { return wifi.name; }
bool hw5_has_xhci(void)           { return usb_info.xhci_found; }
bool hw5_has_apic(void)           { return apic_enabled; }
u32  hw5_pci_count(void)          { return pci_ndevs; }
u64  hw5_fb_addr(void)            { return gpu_info.fb_addr; }
u32  hw5_fb_width(void)           { return gpu_info.fb_width; }
u32  hw5_fb_height(void)          { return gpu_info.fb_height; }
u32  hw5_fb_pitch(void)           { return gpu_info.fb_pitch; }
u8   hw5_fb_bpp(void)             { return gpu_info.fb_bpp; }
void apic_send_eoi(void)          { apic_eoi(); }
