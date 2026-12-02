#!/usr/bin/env python3
"""Build Geo Grid (N64) into a .z64 ROM.

Drives the MIPS cross compiler and libdragon directly instead of make, because
this project lives in a folder whose path contains spaces (libdragon's make
rules break on that).

The three MP3 tracks in the project root are converted to WAV64 with libdragon's
audioconv64 (22 kHz mono ADPCM, the mixer's output rate), packaged into a
DragonFS image with mkdfs, and appended to the ROM.  The game streams them as
background music.

Usage:  python build.py [--clean]
"""
import array
import os
import shutil
import struct
import subprocess
import sys
import wave

ROOT = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(ROOT, "src")
BUILD = os.path.join(ROOT, "build")
HOSTBIN = os.path.join(ROOT, ".toolchain", "hostbin")

SDK = os.environ.get("N64_INST", "C:/n64sdk/n64inst")
TOOLCHAIN = os.environ.get("N64_GCCPREFIX", "C:/n64sdk/mips64")

GCC = os.path.join(TOOLCHAIN, "bin", "mips64-elf-gcc")
N64TOOL = os.path.join(SDK, "bin", "n64tool")
INCLUDE = os.path.join(SDK, "mips64-elf", "include")
LIBDIR = os.path.join(SDK, "mips64-elf", "lib")

CFLAGS = [
    "-march=vr4300", "-mtune=vr4300", "-mabi=o64",
    "-O2", "-std=gnu17",
    "-Wall", "-Wno-unused-function", "-Wno-unused-parameter",
    "-ffunction-sections", "-fdata-sections",
    "-fno-associative-math", "-ffast-math",
    "-DN64",
    "-I" + INCLUDE,
]

LDFLAGS = [
    "-L" + LIBDIR,
    "-ldragon", "-lm", "-ldragonsys", "-lc",
    "-Tn64.ld",
    "-Wl,--gc-sections",
    "-Wl,--wrap=__do_global_ctors",
    "-mabi=o64",
]

SOURCES = ["main.c", "game.c", "draw.c", "save.c", "gwaudio.c"]
ROM_NAME = "geogrid.z64"

# (source track in the project root, name inside the ROM filesystem, seconds
# of dead air to trim from the head).  Chrome Alley opens with 0.7 s of
# digital silence; trimming it at build time lets the title music start as
# soon as the screen appears without a runtime seek (VADPCM streams only
# support seeking to sample 0 or the loop point).
MUSIC = [
    ("Chrome Alley.mp3", "chrome_alley.wav64", 0.700),
    ("Neon Overdrive.mp3", "neon_overdrive.wav64", 0.0),
    ("Pixel Overdrive.mp3", "pixel_overdrive.wav64", 0.0),
]
MUSIC_DIR = os.path.join(BUILD, "music")
DFS_FILE = os.path.join(BUILD, "geogrid.dfs")


def run(cmd, **kw):
    print("  $", " ".join(os.path.basename(c) if i == 0 else c for i, c in enumerate(cmd)))
    return subprocess.run(cmd, check=True, **kw)


def find_tool(name, env_var):
    """Locate a host tool: explicit env var, SDK bin, bundled hostbin, PATH."""
    exe = name + (".exe" if os.name == "nt" else "")
    candidates = [os.environ.get(env_var)]
    for d in (os.path.join(SDK, "bin"), HOSTBIN):
        candidates += [os.path.join(d, name), os.path.join(d, exe)]
    candidates.append(shutil.which(name))
    for cand in candidates:
        if cand and os.path.isfile(cand):
            return cand
    return None


def trim_wav64(src, dst, seconds):
    """Drop the first `seconds` from an uncompressed mono WAV64 into a WAV."""
    blob = open(src, "rb").read()
    if blob[:4] != b"WV64":
        sys.exit("unexpected WAV64 header in %s" % src)
    channels, bits = blob[6], blob[7]
    freq, length, _loop_len, start = struct.unpack(">iiii", blob[8:24])
    if channels != 1 or bits != 16:
        sys.exit("unexpected WAV64 format in %s (%d ch, %d bits)" %
                 (src, channels, bits))

    samples = array.array("h")
    samples.frombytes(blob[start:start + length * 2])
    if sys.byteorder == "little":
        samples.byteswap()
    cut = min(int(seconds * freq), len(samples))
    del samples[:cut]
    if sys.byteorder == "big":   # WAV data is little-endian
        samples.byteswap()

    with wave.open(dst, "wb") as out:
        out.setnchannels(1)
        out.setsampwidth(2)
        out.setframerate(freq)
        out.writeframes(samples.tobytes())


def build_music():
    """Convert the MP3 tracks to WAV64 and pack them into a DFS image."""
    os.makedirs(MUSIC_DIR, exist_ok=True)

    jobs = []
    for src_name, rom_name, trim in MUSIC:
        src = os.path.join(ROOT, src_name)
        dst = os.path.join(MUSIC_DIR, rom_name)
        if not os.path.isfile(src):
            sys.exit("music track missing: %s" % src_name)
        if not os.path.isfile(dst) or os.path.getmtime(dst) < os.path.getmtime(src):
            jobs.append((src, dst, src_name, rom_name, trim))

    if jobs:
        audioconv = find_tool("audioconv64", "AUDIOCONV64")
        if not audioconv:
            sys.exit("audioconv64 not found (looked in N64_INST/bin and "
                     ".toolchain/hostbin); it is needed to convert the MP3 tracks")
        for src, dst, src_name, rom_name, trim in jobs:
            print("[MUS] %s -> %s%s" % (src_name, rom_name,
                  " (trim %.3f s)" % trim if trim else ""))
            # Native mixer rate, mono ADPCM: no runtime resampling, no RSP
            # decode load, and about a third of the size of 22 kHz PCM.
            if trim > 0:
                tmp = os.path.join(BUILD, "music_tmp")
                shutil.rmtree(tmp, ignore_errors=True)
                os.makedirs(tmp)
                raw = os.path.join(tmp, rom_name.replace(".wav64", ".wav64"))
                trimmed = os.path.join(tmp, rom_name.replace(".wav64", ".wav"))
                # Give the tool a full output path (not a directory): its
                # directory mode only understands forward-slash input paths.
                run([audioconv, "--wav-compress", "0", "--wav-mono",
                     "-o", raw, src])
                trim_wav64(raw, trimmed, trim)
                run([audioconv, "--wav-compress", "1", "--wav-resample", "22050",
                     "--wav-mono", "-o", dst, trimmed])
                shutil.rmtree(tmp, ignore_errors=True)
            else:
                run([audioconv, "--wav-compress", "1", "--wav-resample", "22050",
                     "--wav-mono", "-o", dst, src])

    # Drop stale conversions (for example a renamed track) so they do not get
    # packed into the ROM a second time.
    keep = {rom_name for _, rom_name, _ in MUSIC}
    for name in os.listdir(MUSIC_DIR):
        if name not in keep:
            os.remove(os.path.join(MUSIC_DIR, name))

    mkdfs = find_tool("mkdfs", "MKDFS")
    if not mkdfs:
        sys.exit("mkdfs not found (looked in N64_INST/bin and .toolchain/hostbin)")

    print("[DFS] %s" % os.path.basename(DFS_FILE))
    if os.path.exists(DFS_FILE):
        os.remove(DFS_FILE)
    run([mkdfs, DFS_FILE, MUSIC_DIR], stdout=subprocess.DEVNULL)
    return DFS_FILE


def main():
    if "--clean" in sys.argv and os.path.isdir(BUILD):
        shutil.rmtree(BUILD)
    os.makedirs(BUILD, exist_ok=True)

    if not os.path.isfile(GCC + ".exe") and not os.path.isfile(GCC):
        sys.exit("MIPS toolchain not found at %s" % GCC)
    if not (os.path.isfile(N64TOOL) or os.path.isfile(N64TOOL + ".exe")):
        sys.exit("n64tool not found at %s" % N64TOOL)
    n64tool = N64TOOL if os.path.isfile(N64TOOL) else N64TOOL + ".exe"

    objs = []
    for name in SOURCES:
        src = os.path.join(SRC, name)
        obj = os.path.join(BUILD, name.replace(".c", ".o"))
        print("[CC] %s" % name)
        run([GCC] + CFLAGS + ["-c", src, "-o", obj])
        objs.append(obj)

    elf = os.path.join(BUILD, "geogrid.elf")
    print("[LD] %s" % os.path.basename(elf))
    run([GCC, "-o", elf] + objs + LDFLAGS)

    dfs = build_music()

    rom = os.path.join(BUILD, ROM_NAME)
    print("[ROM] %s" % ROM_NAME)

    # Real cartridges (and strict emulators) expect a power-of-two ROM image;
    # a non-padded image is rejected or mis-mapped by some loaders.
    need = os.path.getsize(elf) + os.path.getsize(dfs) + 0x4000
    rom_size = 2 * 1024 * 1024
    while rom_size < need:
        rom_size *= 2

    run([n64tool, "--title", "GEO GRID", "--toc",
         "--size", "%dM" % (rom_size // (1024 * 1024)),
         "--output", rom, "--align", "256", elf, "--align", "16", dfs])

    shutil.copyfile(rom, os.path.join(ROOT, ROM_NAME))

    size = os.path.getsize(rom)
    print("\nOK  %s  (%d bytes, %.2f MiB)" % (rom, size, size / (1024 * 1024)))


if __name__ == "__main__":
    main()
