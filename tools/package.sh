#!/usr/bin/env bash
# Builds OpenUnderworldEditor-<version>-x86_64.tar.gz (+ .sha256): ou-editor, the engine's ou-game and tools, the manual.
# Usage: tools/package.sh [OUT_DIR]       (default: build-package/out)
# Env:   OU_PACKAGE_BUILD_DIR (default build-package), OU_JOBS (default 4), OU_ENGINE_DIR (default: the engine submodule),
#        OU_GIT_DESCRIBE (overrides `git describe`).
# As the engine's packaging/appimage/build-appimage.sh: a Release build without tests, `cmake --install` into a staging
# tree, stripped binaries, every program must get past the loader, no game data. Libraries stay the host's (the tarball
# runs where it was built or on a newer system; the engine's AppImage recipe is the route to a portable bundle).
# Nothing is published. Run heavy steps under a memory cap on a shared machine.
set -euo pipefail

SRC="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="${OU_PACKAGE_BUILD_DIR:-$SRC/build-package}"
OUT="$(mkdir -p "${1:-$BUILD/out}" && cd "${1:-$BUILD/out}" && pwd)"

VERSION="$(sed -nE 's/^project\(OpenUnderworldEditor VERSION ([0-9.]+).*/\1/p' "$SRC/CMakeLists.txt")"
[ -n "$VERSION" ] || { echo "no project(VERSION) in CMakeLists.txt" >&2; exit 1; }
DESC="${OU_GIT_DESCRIBE:-$(git -C "$SRC" describe --tags --match 'v[0-9]*' --dirty --always 2>/dev/null || echo unknown)}"
case "$DESC" in
  "v$VERSION") FULL="$VERSION" ;;
  "v$VERSION"-*) FULL="${DESC#v}" ;;
  *) FULL="$VERSION-git.$DESC" ;;
esac
NAME="OpenUnderworldEditor-$FULL-x86_64"
echo "== OpenUnderworld Editor $FULL"

cmake -S "$SRC" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DOU_EDITOR_TESTS=OFF -DOU_ENGINE_TESTS=OFF \
  ${OU_ENGINE_DIR:+-DOU_ENGINE_DIR="$OU_ENGINE_DIR"} >/dev/null
cmake --build "$BUILD" -j "${OU_JOBS:-4}"
STAGE="$BUILD/stage/$NAME"
rm -rf "$BUILD/stage"
cmake --install "$BUILD" --prefix "$STAGE" --strip >/dev/null
for f in bin/ou-editor bin/ou-game share/doc/OpenUnderworldEditor/manual/README.md; do
  [ -e "$STAGE/$f" ] || { echo "missing $f in the package" >&2; exit 1; }
done
[ "$("$STAGE/bin/ou-editor" --version)" = "ou-editor $VERSION" ] || { echo "the packaged ou-editor does not start" >&2; exit 1; }
for t in "$STAGE"/bin/ou-*; do # past the dynamic loader (a missing host library shows here)
  rc=0; QT_QPA_PLATFORM=offscreen "$t" --help >/dev/null 2>&1 || rc=$?
  [ "$rc" -lt 128 ] || { echo "$t --help died with signal $((rc - 128))" >&2; exit 1; }
  ! ldd "$t" | grep -q 'not found' || { echo "$t: missing libraries"; ldd "$t" | grep 'not found'; exit 1; } >&2
done
rm -f "$OUT/$NAME.tar.gz" "$OUT/$NAME.tar.gz.sha256"
tar -C "$BUILD/stage" -czf "$OUT/$NAME.tar.gz" "$NAME"
( cd "$OUT" && sha256sum "$NAME.tar.gz" > "$NAME.tar.gz.sha256" )
echo "== $OUT/$NAME.tar.gz ($(du -h "$OUT/$NAME.tar.gz" | cut -f1))"
