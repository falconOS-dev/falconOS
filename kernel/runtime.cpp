// Freestanding memory primitives for the kernel.  The compiler may emit
// calls to these even in -ffreestanding code.

using size_t = __SIZE_TYPE__;

extern "C" void* memset(void* destination, int value, size_t count) {
    auto* bytes = static_cast<unsigned char*>(destination);
    for (size_t i = 0; i < count; ++i) {
        bytes[i] = static_cast<unsigned char>(value);
    }
    return destination;
}

extern "C" void* memcpy(void* destination, const void* source, size_t count) {
    auto* out = static_cast<unsigned char*>(destination);
    const auto* in = static_cast<const unsigned char*>(source);
    for (size_t i = 0; i < count; ++i) {
        out[i] = in[i];
    }
    return destination;
}

extern "C" void* memmove(void* destination, const void* source, size_t count) {
    auto* out = static_cast<unsigned char*>(destination);
    const auto* in = static_cast<const unsigned char*>(source);
    using uintptr = __UINTPTR_TYPE__;
    const auto out_address = reinterpret_cast<uintptr>(out);
    const auto in_address = reinterpret_cast<uintptr>(in);
    if (out_address < in_address) {
        for (size_t i = 0; i < count; ++i) {
            out[i] = in[i];
        }
    } else if (out_address > in_address) {
        for (size_t i = count; i != 0; --i) {
            out[i - 1] = in[i - 1];
        }
    }
    return destination;
}

extern "C" int memcmp(const void* left, const void* right, size_t count) {
    const auto* a = static_cast<const unsigned char*>(left);
    const auto* b = static_cast<const unsigned char*>(right);
    for (size_t i = 0; i < count; ++i) {
        if (a[i] != b[i]) {
            return a[i] < b[i] ? -1 : 1;
        }
    }
    return 0;
}
