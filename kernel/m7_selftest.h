#pragma once

void m7_selftest();

// True when M7 found the QEMU scratch marker and therefore formatted/mounted
// the scratch disk.  M8 uses this instead of re-reading the marker, which
// FalconFS formatting overwrites.
bool m7_scratch_authorized();