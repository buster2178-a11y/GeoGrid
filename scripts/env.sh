#!/usr/bin/env bash
# Local N64 toolchain environment for this project.
#
# libdragon's make-based build breaks on this project path (it contains a
# space), so the SDK was built in a space-free tree and this project is built
# from src/ by build.py instead of make:
#
#   MIPS compiler   C:/n64sdk/mips64        (prebuilt libdragon toolchain, GCC 16.2.0)
#   libdragon       C:/n64sdk/libdragon     (built from source there)
#   install prefix  C:/n64sdk/n64inst       (headers, libdragon.a, n64.ld, n64tool)
#
# The host compiler (only needed to build libdragon's own tools) came from:
#   winget install BrechtSanders.WinLibs.POSIX.UCRT

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
export N64_GEO_ROOT="$ROOT"

export N64_GCCPREFIX="${N64_GCCPREFIX:-C:/n64sdk/mips64}"
export N64_INST="${N64_INST:-C:/n64sdk/n64inst}"

export PATH="$N64_INST/bin:$N64_GCCPREFIX/bin:$PATH"

# python is used by build.py and the PPM/PNG helper
PY_WIN="/c/Users/$USER/AppData/Local/Python/pythoncore-3.15-64/python.exe"
if [ -f "$PY_WIN" ]; then
  export N64_GEO_PY="$PY_WIN"
fi

echo "N64_INST=$N64_INST"
echo "N64_GCCPREFIX=$N64_GCCPREFIX"
echo "build with: python build.py"
