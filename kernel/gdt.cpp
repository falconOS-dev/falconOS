#include "gdt.h"
#include "lib.h"
#include "io.h"

namespace {
struct __attribute__((packed)) GdtEntry {
    U16 limit_low;
    U16 base_low;
    U8 base_mid;
    U8 access;
    U8 granularity;
    U8 base_high;
};

struct __attribute__((packed)) TssDescriptor {
    U16 limit_low;
    U16 base_low;
    U8 base_mid;
    U8 access;
    U8 granularity;
    U8 base_high;
    U32 base_upper;
    U32 reserved;
};

struct __attribute__((packed)) GdtTable {
    U64 null;
    GdtEntry kernel_code;
    GdtEntry kernel_data;
    GdtEntry user_code;
    GdtEntry user_data;
    TssDescriptor tss;
};

struct __attribute__((packed)) GdtPointer {
    U16 limit;
    U64 base;
};

struct __attribute__((packed)) Tss {
    U32 reserved0;
    U64 rsp0;
    U64 rsp1;
    U64 rsp2;
    U64 reserved1;
    U64 ist[7];
    U64 reserved2;
    U16 reserved3;
    U16 iomap_base;
};

static_assert(sizeof(GdtEntry) == 8, "GDT entry size");
static_assert(sizeof(TssDescriptor) == 16, "TSS descriptor size");
static_assert(sizeof(GdtTable) == 56, "GDT size");
static_assert(sizeof(Tss) == 104, "TSS size");

alignas(16) static U8 g_interrupt_stack[16 * 1024];
static GdtTable g_gdt;
static Tss g_tss;

void set_entry(GdtEntry& entry, U32 base, U32 limit, U8 access, U8 granularity) {
    entry.limit_low = static_cast<U16>(limit & 0xFFFF);
    entry.base_low = static_cast<U16>(base & 0xFFFF);
    entry.base_mid = static_cast<U8>((base >> 16) & 0xFF);
    entry.access = access;
    entry.granularity = static_cast<U8>(((limit >> 16) & 0x0F) | (granularity & 0xF0));
    entry.base_high = static_cast<U8>((base >> 24) & 0xFF);
}

void set_tss_descriptor(TssDescriptor& entry, U64 base, U32 limit) {
    entry.limit_low = static_cast<U16>(limit & 0xFFFF);
    entry.base_low = static_cast<U16>(base & 0xFFFF);
    entry.base_mid = static_cast<U8>((base >> 16) & 0xFF);
    entry.access = 0x89;  // present, available 64-bit TSS
    entry.granularity = static_cast<U8>((limit >> 16) & 0x0F);
    entry.base_high = static_cast<U8>((base >> 24) & 0xFF);
    entry.base_upper = static_cast<U32>((base >> 32) & 0xFFFFFFFF);
    entry.reserved = 0;
}
}  // namespace

extern "C" void gdt_load(const GdtPointer* pointer, U16 code_selector,
                         U16 data_selector);
extern "C" void tss_load(U16 selector);

void gdt_init() {
    memset(&g_gdt, 0, sizeof(g_gdt));
    set_entry(g_gdt.kernel_code, 0, 0xFFFFF, 0x9A, 0xA0);
    set_entry(g_gdt.kernel_data, 0, 0xFFFFF, 0x92, 0xA0);
    set_entry(g_gdt.user_code, 0, 0xFFFFF, 0xFA, 0xA0);
    set_entry(g_gdt.user_data, 0, 0xFFFFF, 0xF2, 0xA0);

    memset(&g_tss, 0, sizeof(g_tss));
    g_tss.iomap_base = static_cast<U16>(sizeof(Tss));
    g_tss.rsp0 =
        reinterpret_cast<U64>(g_interrupt_stack) + sizeof(g_interrupt_stack);
    set_tss_descriptor(g_gdt.tss, reinterpret_cast<U64>(&g_tss),
                       static_cast<U32>(sizeof(Tss) - 1));

    GdtPointer pointer;
    pointer.limit = static_cast<U16>(sizeof(GdtTable) - 1);
    pointer.base = reinterpret_cast<U64>(&g_gdt);
    gdt_load(&pointer, 0x08, 0x10);
    tss_load(0x28);

    serial_write("falconOS: GDT and TSS loaded\n");
}

void tss_set_kernel_stack(U64 rsp0) {
    g_tss.rsp0 = rsp0;
}

void gdt_reload() {
    GdtPointer pointer;
    pointer.limit = static_cast<U16>(sizeof(GdtTable) - 1);
    pointer.base = reinterpret_cast<U64>(&g_gdt);
    gdt_load(&pointer, 0x08, 0x10);
}
