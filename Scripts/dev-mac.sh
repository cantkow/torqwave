#!/usr/bin/env bash
# Fast native-arch macOS dev iteration script (skip universal x86_64, DMG, and full 128-suite runs).
# Usage:
#   bash Scripts/dev-mac.sh                       # build Torqwave.app and install to /Applications/Torqwave.app
#   bash Scripts/dev-mac.sh --suite mixer,control # also build & run only matching test suites (~1-2s)
#   bash Scripts/dev-mac.sh --open                # relaunch /Applications/Torqwave.app after installing
#   bash Scripts/dev-mac.sh --no-install          # build (and test) without touching /Applications/Torqwave.app
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="$ROOT/build"
SUITES=""
INSTALL=1
OPEN_APP=0
JOBS="$(sysctl -n hw.ncpu 2>/dev/null || echo 8)"

while [ $# -gt 0 ]; do
    case "$1" in
        --suite)       SUITES="$2"; shift 2 ;;
        --no-install)  INSTALL=0; shift ;;
        --open)        OPEN_APP=1; shift ;;
        --jobs)        JOBS="$2"; shift 2 ;;
        --build-dir)   BUILD_DIR="$2"; shift 2 ;;
        *)             echo "Unknown option: $1" >&2; exit 2 ;;
    esac
done

export TORQWAVE_FAST_DEV=1

if [ ! -f "$BUILD_DIR/CMakeCache.txt" ]; then
    CMAKE_ARGS=(-S "$ROOT" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release)
    if command -v ninja >/dev/null 2>&1; then
        CMAKE_ARGS+=(-G Ninja)
    fi
    if command -v ccache >/dev/null 2>&1; then
        CMAKE_ARGS+=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
    else
        CMAKE_ARGS+=(-DTORQWAVE_ENABLE_PCH=ON)
    fi
    cmake "${CMAKE_ARGS[@]}"
fi

TARGETS=(Torqwave)
if [ -n "$SUITES" ]; then
    TARGETS+=(TorqwaveTests)
fi

t0=$(date +%s)
cmake --build "$BUILD_DIR" --target "${TARGETS[@]}" -j "$JOBS"
t1=$(date +%s)
echo "== Built ${TARGETS[*]} in $((t1 - t0))s"

APP="$BUILD_DIR/Torqwave_artefacts/Release/Torqwave.app"
[ -d "$APP" ] || APP="$BUILD_DIR/Torqwave_artefacts/Torqwave.app"

if [ -n "$SUITES" ]; then
    TESTS="$BUILD_DIR/TorqwaveTests_artefacts/Release/TorqwaveTests"
    [ -x "$TESTS" ] || TESTS="$BUILD_DIR/TorqwaveTests_artefacts/TorqwaveTests"
    t2=$(date +%s)
    "$TESTS" --headless --suite "$SUITES"
    t3=$(date +%s)
    echo "== Tests (--suite $SUITES) finished in $((t3 - t2))s"
fi

if [ "$INSTALL" -eq 1 ]; then
    codesign --force --deep --sign - "$APP" >/dev/null 2>&1
    mkdir -p /Applications/Torqwave.app
    rsync -a --delete "$APP/" /Applications/Torqwave.app/
    echo "== Installed to /Applications/Torqwave.app ($(lipo -archs /Applications/Torqwave.app/Contents/MacOS/Torqwave))"
    if [ "$OPEN_APP" -eq 1 ]; then
        pkill -x Torqwave 2>/dev/null || true
        sleep 0.3
        open /Applications/Torqwave.app
    fi
fi
