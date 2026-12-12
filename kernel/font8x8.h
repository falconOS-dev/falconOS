#pragma once

#include "bootinfo.h"

// 8x8 monochrome glyphs for U+0000..U+007F, one byte per row, bit 0 is the
// leftmost pixel.  Public-domain font8x8 by Daniel Hepper (based on public
// domain IBM VGA glyphs); see third_party/font8x8/README.
extern const U8 kFont8x8Basic[128][8];
