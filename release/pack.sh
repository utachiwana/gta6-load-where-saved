#!/bin/sh
# Packs dist/load-where-saved-v<version>.zip and dist/SHA256SUMS.txt. Run ../build.sh first.
# Uses `zip` if it is installed, otherwise the Docker image the build uses (lws-build:1).
set -e
here=$(cd "$(dirname "$0")/.." && { pwd -W 2>/dev/null || pwd; }) # D:/... in Git Bash, for Docker
ver=$(sed -n 's/.*kModVersion\[\] = "\([^"]*\)".*/\1/p' "$here/src/plugin.cpp")
name="load-where-saved-v$ver.zip"
asi="$here/dist/load-where-saved.asi"
[ -n "$ver" ] || { echo "no kModVersion in src/plugin.cpp" >&2; exit 1; }
[ -f "$asi" ] || { echo "no $asi: run build.sh first" >&2; exit 1; }

stage="$here/dist/pkg"
rm -f "$here/dist/$name"
mkdir -p "$stage/plugins"
cp "$asi" "$here/release/load-where-saved.ini" "$stage/plugins/"
cp "$here/release/INSTALL.txt" "$stage/"
if command -v zip >/dev/null 2>&1; then
  (cd "$stage" && zip -q -r "../$name" plugins INSTALL.txt)
else
  MSYS_NO_PATHCONV=1 docker run --rm -v "$here/dist:/out" -w /out/pkg lws-build:1 \
    python3 -m zipfile -c "../$name" plugins INSTALL.txt
fi
rm -f "$stage/plugins/load-where-saved.asi" "$stage/plugins/load-where-saved.ini" "$stage/INSTALL.txt"
rmdir "$stage/plugins" "$stage"
cp "$here/release/load-where-saved.ini" "$here/release/RELEASE_NOTES.md" "$here/dist/"
cd "$here/dist"
if command -v sha256sum >/dev/null 2>&1; then sha256sum "$name" > SHA256SUMS.txt; else shasum -a 256 "$name" > SHA256SUMS.txt; fi
cat SHA256SUMS.txt
