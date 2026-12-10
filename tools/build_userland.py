"""Build the embedded userland `init.elf` (freestanding, no host libc)."""

from __future__ import annotations

import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

CFLAGS = [
    "--target=x86_64-unknown-elf",
    "-std=c11",
    "-O2",
    "-ffreestanding",
    "-fno-stack-protector",
    "-fno-builtin",
    "-fno-pic",
    "-fno-pie",
    "-mno-red-zone",
    "-mno-mmx",
    "-mno-sse",
    "-mno-sse2",
    "-mcmodel=large",
    "-Wall",
    "-Wextra",
    "-Werror",
    "-Iuser/include",
]

SOURCES = [
    "user/src/libc.c",
    "user/src/shell.c",
    "user/src/sockets.c",
    "user/src/init.c",
]


def find(tool: str) -> str:
    found = shutil.which(tool)
    if found is None:
        raise SystemExit(f"error: {tool} not found on PATH")
    return found


def run(command: list[str]) -> None:
    print(" ".join(command), flush=True)
    subprocess.run(command, check=True, cwd=ROOT)


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: build_userland.py OUTPUT.ELF", file=sys.stderr)
        return 2

    clang = find("clang")
    linker = find("ld.lld")

    output = Path(sys.argv[1]).resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    objdir = output.parent
    tag = output.stem + ".objs"
    workdir = objdir / tag
    workdir.mkdir(parents=True, exist_ok=True)

    objects: list[str] = []

    crt0_obj = workdir / "crt0.o"
    run([clang, *CFLAGS, "-c", "user/src/crt0.S", "-o", str(crt0_obj)])
    objects.append(str(crt0_obj))

    for source in SOURCES:
        obj = workdir / (Path(source).stem + ".o")
        run([clang, *CFLAGS, "-c", source, "-o", str(obj)])
        objects.append(str(obj))

    run(
        [
            linker,
            "-m", "elf_x86_64",
            "-T", "user/user.ld",
            "--build-id=none",
            "-nostdlib",
            "-static",
            "-o", str(output),
            *objects,
        ]
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
