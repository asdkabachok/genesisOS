/*
 * genesisOS - process_create64 stub
 * FIX: elf_loader.c calls process_create64() which is declared in genesis.h
 *      but has no implementation. This stub wraps the 32-bit process_create()
 *      so the kernel links. Real 64-bit process creation can be implemented
 *      later without changing callers.
 */
#include "../../include/genesis/genesis.h"

extern u32 process_create(const char *name, u32 entry, u32 stack_size);

u64 process_create64(const char *name, u64 entry, u64 stack_size) {
    /* Cast 64-bit args down to 32-bit. For QEMU/ELF entries in lower 4GB
       this is safe. Returns PID widened to u64. */
    u32 pid = process_create(name, (u32)entry, (u32)stack_size);
    return (u64)pid;
}
