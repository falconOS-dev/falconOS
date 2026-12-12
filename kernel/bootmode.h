#pragma once

// Runtime boot mode, set once by kernel_main from the loader's boot info.
// LIVE means the volume contained \FALCON\LIVE: skip QEMU milestone tests
// that need a scratch disk or host network peers.

void bootmode_set_live(bool live);
bool bootmode_live();
