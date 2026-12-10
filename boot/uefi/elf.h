#pragma once

#include "uefi.h"

constexpr UINT16 ELF_ET_EXEC = 2;
constexpr UINT16 ELF_EM_X86_64 = 0x3E;
constexpr UINT32 ELF_PT_LOAD = 1;

struct Elf64_Ehdr {
    UINT8 e_ident[16];
    UINT16 e_type;
    UINT16 e_machine;
    UINT32 e_version;
    UINT64 e_entry;
    UINT64 e_phoff;
    UINT64 e_shoff;
    UINT32 e_flags;
    UINT16 e_ehsize;
    UINT16 e_phentsize;
    UINT16 e_phnum;
    UINT16 e_shentsize;
    UINT16 e_shnum;
    UINT16 e_shstrndx;
} __attribute__((packed));

struct Elf64_Phdr {
    UINT32 p_type;
    UINT32 p_flags;
    UINT64 p_offset;
    UINT64 p_vaddr;
    UINT64 p_paddr;
    UINT64 p_filesz;
    UINT64 p_memsz;
    UINT64 p_align;
} __attribute__((packed));

static_assert(sizeof(Elf64_Ehdr) == 64, "ELF64 header size");
static_assert(sizeof(Elf64_Phdr) == 56, "ELF64 program header size");
