# Browser plan

The goal is a browser that feels like Firefox/Chrome as soon as the GUI is
usable. There are three materially different interpretations, and they must
not be confused.

## A. Port a real engine (recommended for "real browser")

Target: **Ladybird/LibWeb** (BSD-2-Clause, C++20). It has its own HTML parser,
CSS engine, layout, JavaScript engine (LibJS), image decoders, and a
`headless-browser` target. It does not pull in Chromium or Gecko.

Work required on falconOS:

- POSIX-shaped libc: `mmap`, `pthread`, `futex`, `clock_gettime`, `poll`,
  `open/read/write`, `stat`, `getaddrinfo`.
- TLS 1.3 and certificate validation (M8), plus HTTP/1.1 and HTTP/2.
- 2D raster surface, fonts, PNG/JPEG/WebP decode (M11).
- A browser shell: window, tabs, address bar, input, clipboard, downloads.
- A sandbox boundary for the renderer (can start single-process, then split).

This is the best match for "Firefox/Chrome-like", but it is a multi-month
port, not a small app. It is scheduled after M12.

## B. Our own small engine (fastest to first pixels)

A deliberately limited engine: HTML subset, CSS subset, no full DOM or JS at
first, then add a small JS runtime. This is achievable much sooner and is
fully under our control, but it will not render most of the modern web.

Good for an OS demo and a useful fallback. Not "Chrome-like" in practice.

## C. Run actual Chrome/Firefox binaries (not recommended)

This requires a Linux ABI layer: syscall table, `/proc`, `epoll`, `futex`,
`mmap`/`mprotect` semantics, namespaces, seccomp, DRM/GBM, udev-shaped
device discovery, and enough of the graphics/audio stack to satisfy the
browser. Firefox also needs Rust, which this project forbids. Even a
successful compatibility layer would be a different project from "a normal
OS written from scratch", and browser sandboxing would be the hard part.

If actual branded binaries are a hard requirement, say so before M5. The
kernel ABI and libc design would change substantially.

## Dependencies by milestone

| Dependency | Milestone |
|---|---|
| PCIe + virtio-net/e1000 + TCP/IP + DHCP/DNS | M4 |
| ELF, syscalls, libc, threads/futex, poll, sockets | M5 |
| TLS 1.3, X.509 validation, HTTP/1.1 + HTTP/2 | M8 |
| Raster, fonts, image codecs, input | M11 |
| Window manager, frame scheduling | M12 |
| Engine, browser shell, tabs, storage, downloads | M13 |

## Non-negotiable honesty

- No browser milestone is "done" because a window opens.
- A browser test must load a real HTTPS page over the real network stack
  and render text and images, with measured input-to-pixel latency.
- Until then, the status file will say exactly what is untested.
