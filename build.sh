#!/bin/sh
# Builds dist/load-where-saved.asi (Windows x64 DLL) with mingw-w64.
#
#   VISE_SRC=/path/to/VISE ./build.sh            # needs x86_64-w64-mingw32-g++-posix on PATH
#   VISE_SRC=/path/to/VISE ./build.sh --docker   # same, inside the image from docker/Dockerfile
#
# VISE_SRC is a checkout of https://github.com/letilav0/VISE at tag v0.9.1 (only the headers are used).
set -e
# Absolute path in a form Docker understands: in Git Bash pwd may print its own /tmp or /home, pwd -W does not.
abspath() { (cd "$1" && { pwd -W 2>/dev/null || pwd; }); }
here=$(abspath "$(dirname "$0")")
: "${VISE_SRC:?set VISE_SRC to a VISE v0.9.1 checkout}"
VISE_SRC=$(abspath "$VISE_SRC")
mkdir -p "$here/dist"

cc_cmd='x86_64-w64-mingw32-g++-posix -std=c++20 -O2 -Wall -Wextra -Wno-missing-field-initializers -Wno-cast-function-type -I"$SDK" -I"$CORE" -shared -static -static-libgcc -static-libstdc++ -s -o "$OUT/load-where-saved.asi" "$SRC/plugin.cpp" -Wl,--no-insert-timestamp'

if [ "$1" = "--docker" ]; then
  docker build -q -t lws-build:1 "$here/docker" >/dev/null
  MSYS_NO_PATHCONV=1 docker run --rm \
    -v "$here/src:/src:ro" -v "$VISE_SRC/sdk/include:/sdk:ro" -v "$VISE_SRC/core/include:/core:ro" -v "$here/dist:/out" \
    lws-build:1 sh -c "SDK=/sdk CORE=/core SRC=/src OUT=/out; $cc_cmd"
else
  SDK="$VISE_SRC/sdk/include" CORE="$VISE_SRC/core/include" SRC="$here/src" OUT="$here/dist"
  eval "$cc_cmd"
fi
echo "built dist/load-where-saved.asi"
