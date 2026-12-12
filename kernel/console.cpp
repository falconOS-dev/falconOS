#include "console.h"
#include "font8x8.h"
#include "io.h"
#include "lib.h"
#include "paging.h"

namespace {
constexpr U32 kGlyphWidth = 8;
constexpr U32 kGlyphHeight = 8;
constexpr U32 kBytesPerPixel = 4;
constexpr U32 kDefaultForeground = 0x00D8D8D8;
constexpr U32 kDefaultBackground = 0x00000000;

U64 g_base = 0;
U32 g_width = 0;
U32 g_height = 0;
U32 g_stride = 0;
U32 g_pixel_format = 0;
U32 g_red_mask = 0;
U32 g_green_mask = 0;
U32 g_blue_mask = 0;
U32 g_scale = 1;
U32 g_cols = 0;
U32 g_rows = 0;
U32 g_col = 0;
U32 g_row = 0;
U32 g_foreground = kDefaultForeground;
U32 g_background = kDefaultBackground;
U32 g_escape = 0;
bool g_ready = false;

U32 bit_count(U32 value) {
    U32 count = 0;
    while (value != 0) {
        value &= value - 1;
        ++count;
    }
    return count;
}

U32 bit_shift(U32 value) {
    U32 shift = 0;
    while ((value & 1u) == 0 && shift < 31) {
        value >>= 1;
        ++shift;
    }
    return shift;
}

U32 scale_channel(U32 value, U32 mask) {
    if (mask == 0) {
        return 0;
    }
    const U32 bits = bit_count(mask);
    if (bits == 0) {
        return 0;
    }
    const U32 maximum = bits >= 32 ? 0xFFFFFFFFu : ((1u << bits) - 1u);
    const U32 scaled = (value * maximum + 127u) / 255u;
    return (scaled << bit_shift(mask)) & mask;
}

U32 pack_color(U8 red, U8 green, U8 blue) {
    if (g_pixel_format == 0) {  // PixelRedGreenBlueReserved8BitPerColor
        return static_cast<U32>(red) |
               (static_cast<U32>(green) << 8) |
               (static_cast<U32>(blue) << 16);
    }
    if (g_pixel_format == 1) {  // PixelBlueGreenRedReserved8BitPerColor
        return static_cast<U32>(blue) |
               (static_cast<U32>(green) << 8) |
               (static_cast<U32>(red) << 16);
    }
    return scale_channel(red, g_red_mask) |
           scale_channel(green, g_green_mask) |
           scale_channel(blue, g_blue_mask);
}

U32 color_from_rgb(U32 rgb) {
    return pack_color(static_cast<U8>((rgb >> 16) & 0xFF),
                      static_cast<U8>((rgb >> 8) & 0xFF),
                      static_cast<U8>(rgb & 0xFF));
}

void fill_rect(U32 x, U32 y, U32 width, U32 height, U32 color) {
    const U32 end_x = x + width > g_width ? g_width : x + width;
    const U32 end_y = y + height > g_height ? g_height : y + height;
    for (U32 row = y; row < end_y; ++row) {
        auto* pixels = reinterpret_cast<volatile U32*>(
            g_base + static_cast<U64>(row) * g_stride * kBytesPerPixel);
        for (U32 column = x; column < end_x; ++column) {
            pixels[column] = color;
        }
    }
}

void draw_glyph(U32 cell_column, U32 cell_row, U8 glyph) {
    const U32 origin_x = cell_column * kGlyphWidth * g_scale;
    const U32 origin_y = cell_row * kGlyphHeight * g_scale;
    fill_rect(origin_x, origin_y, kGlyphWidth * g_scale,
              kGlyphHeight * g_scale, g_background);
    if (glyph >= 128) {
        return;
    }
    const U8* rows = kFont8x8Basic[glyph];
    for (U32 row = 0; row < kGlyphHeight; ++row) {
        const U8 bits = rows[row];
        for (U32 column = 0; column < kGlyphWidth; ++column) {
            if ((bits & (1u << column)) == 0) {
                continue;
            }
            fill_rect(origin_x + column * g_scale, origin_y + row * g_scale,
                      g_scale, g_scale, g_foreground);
        }
    }
}

void scroll_one_line() {
    const U32 shift_rows = kGlyphHeight * g_scale;
    if (shift_rows >= g_height) {
        console_clear();
        return;
    }
    const U32 copy_rows = g_height - shift_rows;
    for (U32 row = 0; row < copy_rows; ++row) {
        auto* destination = reinterpret_cast<volatile U32*>(
            g_base + static_cast<U64>(row) * g_stride * kBytesPerPixel);
        const auto* source = reinterpret_cast<const volatile U32*>(
            g_base + static_cast<U64>(row + shift_rows) * g_stride *
                         kBytesPerPixel);
        for (U32 column = 0; column < g_width; ++column) {
            destination[column] = source[column];
        }
    }
    fill_rect(0, copy_rows, g_width, shift_rows, g_background);
    if (g_row != 0) {
        --g_row;
    }
}

void newline() {
    g_col = 0;
    ++g_row;
    if (g_row < g_rows) {
        return;
    }
    scroll_one_line();
    g_row = g_rows - 1;
}
}  // namespace

bool console_init(const FalconFramebuffer& framebuffer) {
    g_ready = false;
    g_base = 0;
    g_escape = 0;

    if (framebuffer.base == 0 || framebuffer.width == 0 ||
        framebuffer.height == 0 || framebuffer.stride < framebuffer.width) {
        return false;
    }
    if (framebuffer.pixel_format == 3) {  // PixelBltOnly
        return false;
    }

    const U64 required =
        (static_cast<U64>(framebuffer.height - 1) * framebuffer.stride +
         framebuffer.width) * kBytesPerPixel;
    const U64 size = framebuffer.size != 0 ? framebuffer.size : required;
    if (size < required) {
        return false;
    }
    if (framebuffer.base + size < framebuffer.base) {
        return false;
    }

    bool mapped = false;
    constexpr U64 kIdentityLimit = 0x100000000ULL;
    if (framebuffer.base < kIdentityLimit &&
        framebuffer.base + size <= kIdentityLimit) {
        const U64 first = framebuffer.base & ~0x1FFFFFULL;
        const U64 end = (framebuffer.base + size + 0x1FFFFFULL) & ~0x1FFFFFULL;
        for (U64 page = first; page < end; page += 0x200000ULL) {
            paging_mark_uncached(page);
        }
        g_base = framebuffer.base;
        mapped = true;
    } else {
        g_base = paging_map_mmio(framebuffer.base, size);
        mapped = g_base != 0;
    }
    if (!mapped) {
        return false;
    }

    g_width = framebuffer.width;
    g_height = framebuffer.height;
    g_stride = framebuffer.stride;
    g_pixel_format = framebuffer.pixel_format;
    g_red_mask = framebuffer.red_mask;
    g_green_mask = framebuffer.green_mask;
    g_blue_mask = framebuffer.blue_mask;
    g_scale = g_width >= 2400 ? 3 : (g_width >= 800 ? 2 : 1);
    g_cols = g_width / (kGlyphWidth * g_scale);
    g_rows = g_height / (kGlyphHeight * g_scale);
    if (g_cols == 0 || g_rows == 0) {
        g_base = 0;
        return false;
    }
    g_foreground = color_from_rgb(kDefaultForeground);
    g_background = color_from_rgb(kDefaultBackground);
    g_col = 0;
    g_row = 0;
    g_ready = true;

    fill_rect(0, 0, g_width, g_height, g_background);
    serial_write("falconOS: M3 framebuffer OK ");
    serial_write_dec(g_width);
    serial_write("x");
    serial_write_dec(g_height);
    serial_write(" scale=");
    serial_write_dec(g_scale);
    serial_write("\n");
    serial_write("falconOS: M8c console ready\n");
    return true;
}

bool console_ready() { return g_ready; }

void console_clear() {
    if (!g_ready) {
        return;
    }
    fill_rect(0, 0, g_width, g_height, g_background);
    g_col = 0;
    g_row = 0;
    g_escape = 0;
}

void console_putc(char c) {
    if (!g_ready) {
        return;
    }

    const U8 value = static_cast<U8>(c);
    if (g_escape == 1) {
        g_escape = value == '[' ? 2 : 0;
        return;
    }
    if (g_escape == 2) {
        if (value == '2') {
            g_escape = 3;
        } else if (value == 'H' || value == 'f') {
            g_col = 0;
            g_row = 0;
            g_escape = 0;
        } else if (value == 'J') {
            console_clear();
        } else {
            g_escape = 0;
        }
        return;
    }
    if (g_escape == 3) {
        if (value == 'J') {
            console_clear();
        } else if (value == 'H' || value == 'f') {
            g_col = 0;
            g_row = 0;
        }
        g_escape = 0;
        return;
    }

    if (value == 0x1B) {
        g_escape = 1;
        return;
    }
    if (value == '\r') {
        g_col = 0;
        return;
    }
    if (value == '\n') {
        newline();
        return;
    }
    if (value == '\b' || value == 0x7F) {
        if (g_col != 0) {
            --g_col;
        } else if (g_row != 0) {
            --g_row;
            g_col = g_cols - 1;
        }
        draw_glyph(g_col, g_row, ' ');
        return;
    }
    if (value == '\t') {
        const U32 next = (g_col + 8) & ~7u;
        while (g_col < next && g_col < g_cols) {
            draw_glyph(g_col, g_row, ' ');
            ++g_col;
        }
        return;
    }
    if (value < 0x20 || value >= 0x80) {
        return;
    }

    draw_glyph(g_col, g_row, value);
    ++g_col;
    if (g_col >= g_cols) {
        newline();
    }
}

void console_write(const char* text) {
    if (text == nullptr) {
        return;
    }
    for (; *text != '\0'; ++text) {
        console_putc(*text);
    }
}
