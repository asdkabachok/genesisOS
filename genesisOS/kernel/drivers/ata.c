/*
 * genesisOS - ATA/IDE Driver
 * Поддержка ATA PIO, LBA28, LBA48
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"

/* Port I/O — определены в genesis.h */
// io_wait removed: defined in genesis.h

#define ATA_PRIMARY_BASE    0x1F0
#define ATA_PRIMARY_CTRL    0x3F6
#define ATA_SECONDARY_BASE  0x170
#define ATA_SECONDARY_CTRL  0x376

#define ATA_REG_DATA      0x00
#define ATA_REG_ERROR     0x01
#define ATA_REG_FEATURES  0x01
#define ATA_REG_SECCOUNT0 0x02
#define ATA_REG_LBA0      0x03
#define ATA_REG_LBA1      0x04
#define ATA_REG_LBA2      0x05
#define ATA_REG_HDDEVSEL  0x06
#define ATA_REG_STATUS    0x07
#define ATA_REG_COMMAND   0x07

#define ATA_SR_BSY  0x80
#define ATA_SR_DRDY 0x40
#define ATA_SR_DF   0x20
#define ATA_SR_DRQ  0x08
#define ATA_SR_ERR  0x01

#define ATA_CMD_READ_PIO       0x20
#define ATA_CMD_READ_PIO_EXT   0x24
#define ATA_CMD_WRITE_PIO      0x30
#define ATA_CMD_WRITE_PIO_EXT  0x34
#define ATA_CMD_CACHE_FLUSH    0xE7
#define ATA_CMD_CACHE_FLUSH_E  0xEA
#define ATA_CMD_IDENTIFY       0xEC

typedef struct {
    u16  base, ctrl;
    u8   slave;
    bool exists, lba48;
    u32  sectors;
    u64  sectors48;
    u32  size_mb;
    char model[41];
    char serial[21];
} ata_disk_t;

#define ATA_MAX_DISKS 4
static ata_disk_t ata_disks[ATA_MAX_DISKS];
static u32 ata_disk_count = 0;

static void ata_delay(ata_disk_t *d) {
    inb(d->ctrl); inb(d->ctrl); inb(d->ctrl); inb(d->ctrl);
}

static bool ata_wait_bsy(ata_disk_t *d, u32 t) {
    for (u32 i=0;i<t;i++) { if(!(inb(d->base+ATA_REG_STATUS)&ATA_SR_BSY)) return true; io_wait(); }
    return false;
}

static bool ata_wait_drq(ata_disk_t *d, u32 t) {
    for (u32 i=0;i<t;i++) {
        u8 s=inb(d->base+ATA_REG_STATUS);
        if(s&(ATA_SR_ERR|ATA_SR_DF)) return false;
        if((s&(ATA_SR_BSY|ATA_SR_DRQ))==ATA_SR_DRQ) return true;
        io_wait();
    }
    return false;
}

static void str_swap(char *dst, u16 *src, u32 words, u32 max) {
    u32 n=(words*2<max-1)?words*2:max-1;
    for(u32 i=0;i<words;i++){u16 w=src[i];u32 j=i*2;if(j<n)dst[j]=(w>>8)&0xFF;if(j+1<n)dst[j+1]=w&0xFF;}
    dst[n]='\0';
    int l=(int)n-1; while(l>=0&&dst[l]==' ')dst[l--]='\0';
}

static void ata_identify_disk(ata_disk_t *d) {
    d->exists=false;
    outb(d->base+ATA_REG_HDDEVSEL, 0xA0|(d->slave<<4));
    ata_delay(d);
    outb(d->base+ATA_REG_SECCOUNT0,0); outb(d->base+ATA_REG_LBA0,0);
    outb(d->base+ATA_REG_LBA1,0); outb(d->base+ATA_REG_LBA2,0);
    outb(d->base+ATA_REG_COMMAND,ATA_CMD_IDENTIFY);
    u8 st=inb(d->base+ATA_REG_STATUS);
    if(!st) return;
    if(!ata_wait_bsy(d,100000)) return;
    if(inb(d->base+ATA_REG_LBA1)||inb(d->base+ATA_REG_LBA2)) return; /* ATAPI */
    if(!ata_wait_drq(d,100000)) return;
    u16 buf[256];
    for(u32 i=0;i<256;i++) buf[i]=inw(d->base+ATA_REG_DATA);
    d->exists=true;
    d->lba48=(buf[83]&(1<<10))!=0;
    if(d->lba48){
        d->sectors48=(u64)buf[100]|((u64)buf[101]<<16)|((u64)buf[102]<<32)|((u64)buf[103]<<48);
        d->size_mb=(u32)(d->sectors48/2048);
    } else {
        d->sectors=(u32)buf[60]|((u32)buf[61]<<16);
        d->size_mb=d->sectors/2048;
    }
    str_swap(d->model, &buf[27], 20, sizeof(d->model));
    str_swap(d->serial,&buf[10], 10, sizeof(d->serial));
}

void ata_init(void) {
    ata_disk_count=0;
    u16 bases[4]={ATA_PRIMARY_BASE,ATA_PRIMARY_BASE,ATA_SECONDARY_BASE,ATA_SECONDARY_BASE};
    u16 ctrls[4]={ATA_PRIMARY_CTRL,ATA_PRIMARY_CTRL,ATA_SECONDARY_CTRL,ATA_SECONDARY_CTRL};
    u8  slaves[4]={0,1,0,1};
    for(u32 i=0;i<4;i++){
        ata_disks[i].base=bases[i]; ata_disks[i].ctrl=ctrls[i]; ata_disks[i].slave=slaves[i];
        ata_identify_disk(&ata_disks[i]);
        if(ata_disks[i].exists) ata_disk_count++;
    }
}

u32 ata_read_sectors(u32 dn, u64 lba, u32 count, void *buf) {
    if(dn>=ATA_MAX_DISKS||!ata_disks[dn].exists||!count||count>256) return 0;
    ata_disk_t *d=&ata_disks[dn];
    if(!ata_wait_bsy(d,100000)) return 0;
    if(d->lba48&&(lba>=0x10000000ULL||count>128)){
        outb(d->base+ATA_REG_HDDEVSEL,0x40|(d->slave<<4)); ata_delay(d);
        outb(d->base+ATA_REG_SECCOUNT0,(count>>8)&0xFF);
        outb(d->base+ATA_REG_LBA0,(lba>>24)&0xFF);
        outb(d->base+ATA_REG_LBA1,(lba>>32)&0xFF);
        outb(d->base+ATA_REG_LBA2,(lba>>40)&0xFF);
        outb(d->base+ATA_REG_SECCOUNT0,count&0xFF);
        outb(d->base+ATA_REG_LBA0,lba&0xFF);
        outb(d->base+ATA_REG_LBA1,(lba>>8)&0xFF);
        outb(d->base+ATA_REG_LBA2,(lba>>16)&0xFF);
        outb(d->base+ATA_REG_COMMAND,ATA_CMD_READ_PIO_EXT);
    } else {
        outb(d->base+ATA_REG_HDDEVSEL,0xE0|(d->slave<<4)|((lba>>24)&0x0F)); ata_delay(d);
        outb(d->base+ATA_REG_SECCOUNT0,count&0xFF);
        outb(d->base+ATA_REG_LBA0,lba&0xFF);
        outb(d->base+ATA_REG_LBA1,(lba>>8)&0xFF);
        outb(d->base+ATA_REG_LBA2,(lba>>16)&0xFF);
        outb(d->base+ATA_REG_COMMAND,ATA_CMD_READ_PIO);
    }
    u16 *b=(u16*)buf;
    for(u32 s=0;s<count;s++){
        if(!ata_wait_drq(d,100000)) return s;
        for(u32 i=0;i<256;i++) b[s*256+i]=inw(d->base+ATA_REG_DATA);
    }
    return count;
}

u32 ata_write_sectors(u32 dn, u64 lba, u32 count, const void *buf) {
    if(dn>=ATA_MAX_DISKS||!ata_disks[dn].exists||!count||count>256) return 0;
    ata_disk_t *d=&ata_disks[dn];
    if(!ata_wait_bsy(d,100000)) return 0;
    if(d->lba48&&(lba>=0x10000000ULL||count>128)){
        outb(d->base+ATA_REG_HDDEVSEL,0x40|(d->slave<<4)); ata_delay(d);
        outb(d->base+ATA_REG_SECCOUNT0,(count>>8)&0xFF);
        outb(d->base+ATA_REG_LBA0,(lba>>24)&0xFF);
        outb(d->base+ATA_REG_LBA1,(lba>>32)&0xFF);
        outb(d->base+ATA_REG_LBA2,(lba>>40)&0xFF);
        outb(d->base+ATA_REG_SECCOUNT0,count&0xFF);
        outb(d->base+ATA_REG_LBA0,lba&0xFF);
        outb(d->base+ATA_REG_LBA1,(lba>>8)&0xFF);
        outb(d->base+ATA_REG_LBA2,(lba>>16)&0xFF);
        outb(d->base+ATA_REG_COMMAND,ATA_CMD_WRITE_PIO_EXT);
    } else {
        outb(d->base+ATA_REG_HDDEVSEL,0xE0|(d->slave<<4)|((lba>>24)&0x0F)); ata_delay(d);
        outb(d->base+ATA_REG_SECCOUNT0,count&0xFF);
        outb(d->base+ATA_REG_LBA0,lba&0xFF);
        outb(d->base+ATA_REG_LBA1,(lba>>8)&0xFF);
        outb(d->base+ATA_REG_LBA2,(lba>>16)&0xFF);
        outb(d->base+ATA_REG_COMMAND,ATA_CMD_WRITE_PIO);
    }
    const u16 *b=(const u16*)buf;
    for(u32 s=0;s<count;s++){
        if(!ata_wait_drq(d,100000)) return s;
        for(u32 i=0;i<256;i++) outw(d->base+ATA_REG_DATA,b[s*256+i]);
    }
    outb(d->base+ATA_REG_COMMAND,d->lba48?ATA_CMD_CACHE_FLUSH_E:ATA_CMD_CACHE_FLUSH);
    ata_wait_bsy(d,100000);
    return count;
}

u32  ata_get_disk_count(void)      { return ata_disk_count; }
bool ata_disk_exists(u32 n)        { return n<ATA_MAX_DISKS&&ata_disks[n].exists; }
bool ata_disk_lba48(u32 n)         { return n<ATA_MAX_DISKS&&ata_disks[n].lba48; }
u32  ata_disk_size_mb(u32 n)       { return n<ATA_MAX_DISKS?ata_disks[n].size_mb:0; }
const char* ata_disk_model(u32 n)  { return n<ATA_MAX_DISKS?ata_disks[n].model:""; }
const char* ata_disk_serial(u32 n) { return n<ATA_MAX_DISKS?ata_disks[n].serial:""; }
