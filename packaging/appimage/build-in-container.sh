#!/usr/bin/env bash
# Builds the release AppImage and tarball with build-appimage.sh inside the engine's Ubuntu 24.04 build image
# (engine/packaging/appimage/Containerfile), so they run on any x86_64 distro with glibc >= 2.39 ("== floor:" line).
# Usage: packaging/appimage/build-in-container.sh [OUT_DIR]   (default: build-appimage-noble/out)
# Env:   OU_APPIMAGE_BUILD_DIR (default build-appimage-noble; incremental), OU_TOOLS_CACHE, OU_JOBS (4),
#        OU_CONTAINER_MEMORY (8g). Needs docker usable without sudo. The source is mounted read-only.
set -euo pipefail

SRC="$(cd "$(dirname "$0")/../.." && pwd)"
BUILD="${OU_APPIMAGE_BUILD_DIR:-$SRC/build-appimage-noble}"
OUT="${1:-$BUILD/out}"
CACHE="${OU_TOOLS_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/openunderworld-appimage-tools}"
command -v docker >/dev/null || { echo "build-in-container.sh: docker not found" >&2; exit 1; }
[ -f "$SRC/engine/packaging/appimage/Containerfile" ] || { echo "no engine checkout (git submodule update --init)" >&2; exit 1; }
mkdir -p "$BUILD" "$OUT" "$CACHE"
IMAGE=openunderworld-appimage:noble
docker build -q -t "$IMAGE" -f "$SRC/engine/packaging/appimage/Containerfile" "$SRC/engine/packaging/appimage" >/dev/null
DESC="$(git -C "$SRC" describe --tags --match 'v[0-9]*' --dirty --always 2>/dev/null || echo unknown)"
exec docker run --rm --memory="${OU_CONTAINER_MEMORY:-8g}" --memory-swap="${OU_CONTAINER_MEMORY:-8g}" \
  --user "$(id -u):$(id -g)" \
  -v "$SRC:/src:ro" -v "$(cd "$BUILD" && pwd):/build" -v "$(cd "$OUT" && pwd):/out" -v "$CACHE:/tools" \
  -e OU_APPIMAGE_BUILD_DIR=/build -e OU_TOOLS_CACHE=/tools -e OU_JOBS="${OU_JOBS:-4}" -e OU_GIT_DESCRIBE="$DESC" \
  "$IMAGE" /src/packaging/appimage/build-appimage.sh /out
