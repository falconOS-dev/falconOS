#include "pic.h"
#include "io.h"

namespace {
constexpr U16 kMasterCommand = 0x20;
constexpr U16 kMasterData = 0x21;
constexpr U16 kSlaveCommand = 0xA0;
constexpr U16 kSlaveData = 0xA1;
}  // namespace

void pic_init() {
    outb(kMasterCommand, 0x11);
    outb(kSlaveCommand, 0x11);
    outb(kMasterData, 0x20);   // master vectors 0x20-0x27
    outb(kSlaveData, 0x28);    // slave vectors 0x28-0x2F
    outb(kMasterData, 0x04);   // slave on IRQ2
    outb(kSlaveData, 0x02);    // cascade identity
    outb(kMasterData, 0x01);   // 8086 mode
    outb(kSlaveData, 0x01);
    outb(kMasterData, 0xFA);   // unmask IRQ0 and cascade
    outb(kSlaveData, 0xFF);    // mask all slave IRQs
}

void pic_mask_all() {
    outb(kMasterData, 0xFF);
    outb(kSlaveData, 0xFF);
}

void pic_send_eoi(U32 irq) {
    if (irq >= 8) {
        outb(kSlaveCommand, 0x20);
    }
    outb(kMasterCommand, 0x20);
}
