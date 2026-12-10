#include "bootloader.h"
#include "elf.h"
#include "io.h"

namespace {
constexpr UINT64 kPageSize = 0x1000;

void copy_bytes(UINT8* destination, const UINT8* source, UINTN count) {
    for (UINTN i = 0; i < count; ++i) {
        destination[i] = source[i];
    }
}

void zero_bytes(UINT8* destination, UINTN count) {
    for (UINTN i = 0; i < count; ++i) {
        destination[i] = 0;
    }
}
}  // namespace

bool falcon_load_elf(EFI_BOOT_SERVICES* boot_services, const void* image,
                     UINTN size, UINT64* entry, UINT64* physical_base) {
    if (boot_services == nullptr || image == nullptr || entry == nullptr ||
        physical_base == nullptr || size < sizeof(Elf64_Ehdr)) {
        return false;
    }

    const auto* header = static_cast<const Elf64_Ehdr*>(image);
    if (header->e_ident[0] != 0x7F || header->e_ident[1] != 'E' ||
        header->e_ident[2] != 'L' || header->e_ident[3] != 'F' ||
        header->e_ident[4] != 2 || header->e_ident[5] != 1) {
        falcon_print("falconOS: not an ELF64 little-endian file\n");
        return false;
    }

    if (header->e_type != ELF_ET_EXEC ||
        header->e_machine != ELF_EM_X86_64 ||
        header->e_phentsize != sizeof(Elf64_Phdr) ||
        header->e_phnum == 0) {
        falcon_print("falconOS: unsupported ELF type/machine\n");
        return false;
    }

    if (header->e_phoff > size ||
        header->e_phnum >
            (size - header->e_phoff) / sizeof(Elf64_Phdr)) {
        falcon_print("falconOS: ELF program headers out of range\n");
        return false;
    }

    UINT64 lowest = ~0ULL;
    const auto* program_headers = reinterpret_cast<const Elf64_Phdr*>(
        static_cast<const UINT8*>(image) + header->e_phoff);

    for (UINT16 index = 0; index < header->e_phnum; ++index) {
        const Elf64_Phdr& segment = program_headers[index];
        if (segment.p_type != ELF_PT_LOAD || segment.p_memsz == 0) {
            continue;
        }
        if (segment.p_filesz > segment.p_memsz ||
            segment.p_offset > size ||
            segment.p_filesz > size - segment.p_offset) {
            falcon_print("falconOS: ELF segment out of range\n");
            return false;
        }

        const UINT64 destination =
            segment.p_paddr != 0 ? segment.p_paddr : segment.p_vaddr;
        const UINT64 page = destination & ~(kPageSize - 1);
        const UINT64 page_offset = destination - page;
        const UINT64 pages =
            (page_offset + segment.p_memsz + kPageSize - 1) / kPageSize;

        EFI_PHYSICAL_ADDRESS address = page;
        const EFI_STATUS status = boot_services->AllocatePages(
            AllocateAddress, EfiLoaderData, pages, &address);
        if (efi_error(status) || address != page) {
            falcon_print("falconOS: cannot allocate kernel segment at ");
            falcon_print_hex(page);
            falcon_print("\n");
            return false;
        }

        auto* output = reinterpret_cast<UINT8*>(destination);
        const auto* input = static_cast<const UINT8*>(image) + segment.p_offset;
        copy_bytes(output, input, segment.p_filesz);
        zero_bytes(output + segment.p_filesz,
                   segment.p_memsz - segment.p_filesz);

        if (page < lowest) {
            lowest = page;
        }

        falcon_print("falconOS: segment paddr=");
        falcon_print_hex(destination);
        falcon_print(" filesz=");
        falcon_print_hex(segment.p_filesz);
        falcon_print(" memsz=");
        falcon_print_hex(segment.p_memsz);
        falcon_print("\n");
    }

    if (lowest == ~0ULL) {
        falcon_print("falconOS: ELF has no loadable segments\n");
        return false;
    }

    *entry = header->e_entry;
    *physical_base = lowest;
    return true;
}
