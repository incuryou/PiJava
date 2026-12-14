#!/usr/bin/env bash
# Linux desktop replay with the bundled Java classes and the release test flags.
set -euo pipefail
# Prefer the source tree containing this script. A detached validation copy
# (as in earlier releases) is run with the source root as working directory.
here="$(CDPATH= cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)"
if [[ -f "$here/build.py" && -f "$here/../src/j2mevm.cpp" ]]; then
    cd -- "$here/.."
elif [[ ! -f tools/build.py || ! -f src/j2mevm.cpp ]]; then
    echo "Run the detached desktop-build.sh from the PiJava source root." >&2
    exit 2
fi

# verify_frozen_java() creates a temporary directory under build/.
mkdir -p build/desktop
python3 -B -c 'import sys; sys.path.insert(0, "tools"); import build; build.verify_frozen_java()'
flags=(-O2 -ffile-prefix-map="$PWD=.")
version="$(python3 -B -c 'import sys; sys.path.insert(0,"tools"); import build; print(build.VERSION)')"
g++ --param=ggc-min-expand=15 --param=ggc-min-heapsize=32768 "${flags[@]}" -std=c++17 -fno-exceptions -Isrc "-DJ2ME_VERSION=\"$version\"" -DJ2ME_SEPARATE_RASTER_LINE -c src/j2mevm.cpp -o build/desktop/j2mevm.o
g++ "${flags[@]}" -std=c++17 -fno-exceptions -Isrc -c src/raster_line.cpp -o build/desktop/raster_line.o
gcc "${flags[@]}" -std=c11 -c src/puff.c -o build/desktop/puff.o
g++ build/desktop/{j2mevm,raster_line,puff}.o -ldl -o build/j2mevm
sha256sum build/j2mevm
