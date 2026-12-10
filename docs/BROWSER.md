# Browser plan

The goal is a browser that feels like Firefox/Chrome as soon as the GUI is
usable. There are three materially different interpretations, and they must
not be confused.

## A. Port a real engine (chosen: Ladybird/LibWeb)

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

## C. Run the actual Chrome binary (M14, explicitly requested)

The user wants actual Chrome after the GUI, so this is now a scheduled
compatibility track rather than a rejected option. It means a Linux ABI
layer: syscall table, `/proc`, `epoll`, `futex`, `mmap`/`mprotect`
semantics, namespaces, seccomp, DRM/GBM or software GL, udev-shaped device
discovery, X11/Wayland, and fontconfig.

Firefox is not the target: Gecko depends on Rust, which this project
forbids. Chrome is the branded target. See `docs/COMPATIBILITY.md` for the
required surface, the `--no-sandbox` development caveat, and the definition
of done.

## Dependencies by milestone

| Dependency | Milestone |
|---|---|
| PCIe + virtio-net/e1000 + TCP/IP + DHCP/DNS | M4 |
| ELF, syscalls, libc, threads/futex, poll, sockets | M5 |
| TLS 1.3, X.509 validation, HTTP/1.1 + HTTP/2 | M8 |
| Raster, fonts, image codecs, input | M11 |
| Window manager, frame scheduling | M12 |
| Engine, browser shell, tabs, storage, downloads | M13 |
| Linux ABI, X11/Wayland, software GL, Chrome | M14 |
| PE loader, Win32 API, `flcos convert` | M15 |

## Non-negotiable honesty

- No browser milestone is "done" because a window opens.
- A browser test must load a real HTTPS page over the real network stack
  and render text and images, with measured input-to-pixel latency.
- Until then, the status file will say exactly what is untested.
