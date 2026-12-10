# Compatibility tracks

Two requested capabilities are deliberately separate from "write a normal OS
and a browser". Both are compatibility layers, and both need their own tests.
Neither is faked by a wrapper that opens a window.

## 1. Actual Chrome (M14)

Chrome is a Linux ELF binary using glibc, X11/Wayland, fontconfig, and a
sandbox built from namespaces and seccomp. Running it means implementing a
Linux ABI, not porting Chrome's source.

### Minimum surface for a first page load

- ELF64 loader that accepts glibc-linked PIE executables and shared objects.
- Linux syscall numbers for memory, files, futex, signals, clocks, sockets,
  `epoll`, `ioctl`, `prctl`, and process/thread creation.
- `/proc/self/*`, `/dev/urandom`, `/dev/null`, `/sys` stubs sufficient for
  Chrome's startup probes.
- Thread-local storage, `pthread`, `dlopen`/`dlsym`, and C++ exceptions across
  our libc boundary (Chrome depends on these).
- An X11 protocol server or Wayland compositor endpoint backed by the M11/M12
  compositor, including input events, clipboard, and SHM buffers.
- Fontconfig-compatible font enumeration.
- HTTP/1.1, HTTP/2, TLS 1.3, DNS, and a working system proxy path (M4/M8).
- Software rasterization through SwiftShader first. GPU acceleration comes
  after the GP107 Vulkan/GL path is real.

### Sandbox

Chrome refuses to run as root with the sandbox enabled, and its sandbox uses
user namespaces, seccomp-BPF, and `clone` flags. falconOS must implement those
or Chrome runs with `--no-sandbox`.

`--no-sandbox` is acceptable **only** as a development bring-up step. A
release claim requires the real sandbox, or an explicit statement that the
browser is unsandboxed and why that is acceptable for the user's threat model.

### Definition of done

- Chrome starts from a cold boot, loads a real HTTPS page over the falconOS
  network stack, renders text and images, accepts keyboard/mouse input, and
  survives a tab crash without taking down the system.
- Input-to-pixel latency is measured, not estimated.
- The exact Chrome version and the sandbox mode are printed in the test log.

This is multi-month work. It is scheduled after the GUI because every part of
it depends on the compositor, input, fonts, and the network/TLS stack.

## 2. Windows applications and `flcos convert` (M15)

The requested command is:

```sh
flcos convert path/to/app.exe path/to/out/
```

A `.exe` contains compiled machine code. There is no reliable automatic
"recompile to my OS" step: decompilation loses types, inlining, templates,
and often cannot reconstruct buildable source. The command can still be real
and useful, but it means **package plus bind**, not source recovery.

### What `flcos convert` does

1. Validate the PE: DOS header, PE signature, machine (`x86_64` first),
   optional-header magic, subsystem, and section table.
2. Reject unsupported architectures and kernel drivers immediately.
3. Read the import directory. Resolve each `DLL!symbol` against the falconOS
   Win32 compatibility database.
4. Emit a falconOS executable container: the original PE plus a manifest of
   resolved imports, or a rewritten file with import thunks pointing at our
   shim DLLs.
5. Print a report:
   - imports resolved,
   - imports missing,
   - DLLs that will be emulated,
   - whether the application is expected to launch.
6. Exit non-zero if required imports are missing. A conversion that cannot
   run must not claim success.

### Runtime

- PE32+ loader, relocations, TLS callbacks, exception/unwind tables.
- `kernel32`, `user32`, `gdi32`, `advapi32`, `shell32`, `ole32` subsets.
- Win32 window messages mapped onto the falconOS window manager.
- GDI drawing mapped onto our 2D raster surface.
- Registry stored as a normal falconOS file hierarchy.
- Threads, synchronization, timers, and file I/O on falconOS primitives.

### What will not work automatically

- .NET / CLR applications (needs a CLR or AOT runtime).
- Kernel-mode drivers.
- Anti-cheat and DRM that require undocumented kernel behavior.
- Arbitrary DirectX 9/11/12 titles (needs D3D translation or a Vulkan/GL
  implementation plus shader translation).
- Applications whose installer writes to protected system locations or
  expects a specific Windows build number.

The converter must classify these rather than pretend.

### Definition of done

- A small set of real Win32 GUI applications (chosen and listed in
  `STATUS.md`) convert and run, with a screenshot and an automated launch
  test.
- At least one application that uses files, threads, timers, and GDI passes.
- Unsupported applications produce a precise import/subsystem report.
- `flcos convert` is tested against a corpus of PEs in CI, including malformed
  files, without executing them.

### If source is available

Porting source is always better. Build it with the falconOS toolchain against
our headers and libc; do not run it through `flcos convert`. The converter is
for binaries whose source is unavailable.

## Ordering

M14 (Linux ABI + Chrome) and M15 (Windows compatibility) both come after
M12. They can proceed in parallel only if the compositor, input, fonts, and
network interfaces are stable. M13 (Ladybird) is not a prerequisite for
either, but it exercises the same GUI and network surface.
