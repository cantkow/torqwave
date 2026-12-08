#!/bin/bash
# Generates and builds Torqwave for iOS / iPadOS (M5 iPad Pro arm64 or iPad Pro Simulator).
#
# Usage:
#   bash Scripts/build-ios.sh [--device | --simulator] [--config Release|Debug] [--team <TEAM_ID>] [--open] [--run-sim]
#
# Examples:
#   # Generate & build for physical M5 iPad Pro (unsigned archive/check, or signed with --team):
#   bash Scripts/build-ios.sh --device --open
#
#   # Build and launch directly in the iPad Pro 13-inch (M5) Simulator:
#   bash Scripts/build-ios.sh --simulator --run-sim
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
mode="device"
config="Release"
team=""
open_xcode=0
run_sim=0
jobs="$(sysctl -n hw.ncpu 2>/dev/null || echo 8)"

while [ $# -gt 0 ]; do
    case "$1" in
        --device)    mode="device"; shift ;;
        --simulator) mode="simulator"; shift ;;
        --config)    config="$2"; shift 2 ;;
        --team)      team="$2"; shift 2 ;;
        --jobs)      jobs="$2"; shift 2 ;;
        --open)      open_xcode=1; shift ;;
        --run-sim)   mode="simulator"; run_sim=1; shift ;;
        *)           echo "Unknown option: $1" >&2; exit 2 ;;
    esac
done

host_dir="$root/build-host-tools"
echo "== 1/3 Building host macOS torqcore_embed tool"
cmake -S "$root/TorqCore" -B "$host_dir" -DCMAKE_BUILD_TYPE=Release -DTORQCORE_BUILD_TESTS=OFF
cmake --build "$host_dir" --target torqcore_embed -j "$jobs"
embed_exe="$host_dir/torqcore_embed"
[ -x "$embed_exe" ] || { echo "Missing host torqcore_embed at $embed_exe" >&2; exit 1; }

build_dir="$root/build-ios"
if [ "$mode" = "simulator" ]; then
    sdk="iphonesimulator"
    archs="$(uname -m)"
else
    sdk="iphoneos"
    archs="arm64"
fi

echo "== 2/3 Configuring Xcode project for iPadOS ($sdk, $archs)"
cmake_args=(
    -S "$root"
    -B "$build_dir"
    -G Xcode
    -DCMAKE_SYSTEM_NAME=iOS
    -DCMAKE_OSX_DEPLOYMENT_TARGET=17.0
    "-DCMAKE_OSX_ARCHITECTURES=$archs"
    "-DTORQCORE_EMBED_EXE=$embed_exe"
    -DTORQWAVE_BUILD_TESTS=OFF
    -DTORQCORE_BUILD_TESTS=OFF
)
if [ -n "$team" ]; then
    cmake_args+=("-DCMAKE_XCODE_ATTRIBUTE_DEVELOPMENT_TEAM=$team" "-DCMAKE_XCODE_ATTRIBUTE_CODE_SIGN_STYLE=Automatic")
fi
cmake "${cmake_args[@]}"

echo "== 3/3 Building Torqwave ($config, $sdk)"
xcode_args=(
    -project "$build_dir/Torqwave.xcodeproj"
    -scheme Torqwave
    -configuration "$config"
    -sdk "$sdk"
    -jobs "$jobs"
    ARCHS="$archs"
    ONLY_ACTIVE_ARCH=NO
)
if [ -n "$team" ]; then
    xcode_args+=(DEVELOPMENT_TEAM="$team" CODE_SIGN_STYLE=Automatic -allowProvisioningUpdates)
else
    xcode_args+=(CODE_SIGNING_ALLOWED=NO CODE_SIGNING_REQUIRED=NO CODE_SIGN_IDENTITY="")
fi

xcodebuild "${xcode_args[@]}" build

app_path="$(find "$build_dir" -path "*/Torqwave.app" -maxdepth 5 | head -n 1)"
echo "== Built: ${app_path:-$build_dir}"

if [ "$run_sim" = 1 ] && [ -n "$app_path" ]; then
    sim_udid="$(xcrun simctl list devices available | awk -F '[()]' '/iPad Pro 13-inch \(M5\)|iPad Pro 13-inch/{print $(NF-3); exit}')"
    if [ -z "$sim_udid" ]; then
        sim_udid="$(xcrun simctl list devices available | awk -F '[()]' '/iPad Pro/{print $(NF-3); exit}')"
    fi
    if [ -n "$sim_udid" ]; then
        echo "== Booting Simulator $sim_udid and launching Torqwave"
        xcrun simctl boot "$sim_udid" 2>/dev/null || true
        open -a Simulator || true
        xcrun simctl install "$sim_udid" "$app_path"
        xcrun simctl launch "$sim_udid" org.torqwave.editor
    else
        echo "No available iPad Pro simulator found." >&2
    fi
fi

if [ "$open_xcode" = 1 ]; then
    open "$build_dir/Torqwave.xcodeproj"
fi
