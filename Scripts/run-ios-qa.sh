#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
UDID="${IOS_SIM_UDID:-}"
if [[ -z "$UDID" ]]; then
    UDID="$(xcrun simctl list devices booted -j | python3 -c 'import json,sys; d=json.load(sys.stdin)["devices"]; print(next((dev["udid"] for devs in d.values() for dev in devs if dev.get("state")=="Booted" and "iPad" in dev.get("name","")), ""))')"
fi
if [[ -z "$UDID" ]]; then
    UDID="$(xcrun simctl list devices available -j | python3 -c 'import json,sys; d=json.load(sys.stdin)["devices"]; devs=[dev for arr in d.values() for dev in arr if dev.get("isAvailable") and "iPad Pro" in dev.get("name","")]; print(devs[-1]["udid"] if devs else "")')"
fi
if [[ -z "$UDID" ]]; then
    echo "ERROR: No iPad Simulator found. Set IOS_SIM_UDID=<udid>." >&2
    exit 1
fi
SHOTS_DIR="$ROOT/tmp/ios-qa"
APP_BUNDLE="$ROOT/build-ios/Torqwave_artefacts/Release/Torqwave.app"

rm -rf "$SHOTS_DIR"
mkdir -p "$SHOTS_DIR"

echo "== 1/4 Building Torqwave for iphonesimulator (arm64)"
bash "$ROOT/Scripts/build-ios.sh" --simulator

echo "== 2/4 Booting M5 iPad Pro Simulator ($UDID) & staging test media"
xcrun simctl boot "$UDID" 2>/dev/null || true
xcrun simctl bootstatus "$UDID" -b
xcrun simctl terminate "$UDID" org.torqwave.editor 2>/dev/null || true
xcrun simctl install "$UDID" "$APP_BUNDLE"

DATA_DIR="$(xcrun simctl get_app_container "$UDID" org.torqwave.editor data)"
INPUT_DIR="$DATA_DIR/Documents/qa_input"
OUT_DIR="$DATA_DIR/Documents/qa_out"
rm -rf "$INPUT_DIR" "$OUT_DIR" "$DATA_DIR/Library/Application Support/Torqwave/Recovery"
mkdir -p "$INPUT_DIR" "$OUT_DIR"

# Stage real 24-bit FLAC sample
SAMPLE="$(find "$ROOT/Data/Samples" -name '*.flac' | sort | head -n 1)"
cp "$SAMPLE" "$INPUT_DIR/qa_audio.flac"

# Generate a real 2.5s 1280x720 H.264 MP4 with a hard scene cut at 1.2s + 440 Hz stereo audio
if command -v ffmpeg >/dev/null 2>&1; then
    ffmpeg -y -hide_banner -loglevel error \
        -f lavfi -i "testsrc=duration=1.2:size=1280x720:rate=30" \
        -f lavfi -i "color=c=0xff5c1f:duration=1.3:size=1280x720:rate=30" \
        -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=2.5" \
        -filter_complex "[0:v][1:v]concat=n=2:v=1:a=0[v]" \
        -map "[v]" -map 2:a \
        -c:v libx264 -pix_fmt yuv420p -g 15 -c:a aac -b:a 192k \
        "$INPUT_DIR/qa_video.mp4"
fi

echo "== 3/4 Launching Torqwave live iOS QA suite (25 screens)"
LAUNCH_OUT="$(xcrun simctl launch "$UDID" org.torqwave.editor --ios-qa-suite "$OUT_DIR")"
echo "LAUNCH: $LAUNCH_OUT"
APP_PID="$(echo "$LAUNCH_OUT" | awk '{print $2}')"

START_TS="$(date +%s)"
CAPTURED=0
while true; do
    if [ -f "$OUT_DIR/done.txt" ]; then
        echo "== Suite finished cleanly ($CAPTURED screenshots captured)"
        break
    fi

    if [ -f "$OUT_DIR/ready.txt" ]; then
        NAME="$(tr -d '\r\n' < "$OUT_DIR/ready.txt")"
        rm -f "$OUT_DIR/ready.txt"
        xcrun simctl io "$UDID" screenshot "$SHOTS_DIR/${NAME}.png" >/dev/null 2>&1
        CAPTURED=$((CAPTURED + 1))
        echo "  [$CAPTURED] Captured ${NAME}.png"
        echo "ok" > "$OUT_DIR/ack.txt"
    fi

    if ! ps -p "$APP_PID" >/dev/null 2>&1; then
        echo "!! WARNING: Torqwave process $APP_PID exited early before done.txt!"
        break
    fi

    NOW_TS="$(date +%s)"
    if [ $((NOW_TS - START_TS)) -gt 180 ]; then
        echo "!! TIMEOUT waiting for iOS QA suite after 180s"
        break
    fi

    sleep 0.1
done

echo "== 4/4 QA Report & Log"
if [ -f "$OUT_DIR/report.txt" ]; then
    echo "--- QA REPORT ---"
    cat "$OUT_DIR/report.txt"
    cp "$OUT_DIR/report.txt" "$SHOTS_DIR/report.txt"
fi
if [ -f "$DATA_DIR/Library/Logs/Torqwave/Torqwave.log" ]; then
    echo "--- TORQWAVE LOG (tail) ---"
    tail -n 30 "$DATA_DIR/Library/Logs/Torqwave/Torqwave.log"
fi
ls -lh "$SHOTS_DIR"/*.png 2>/dev/null || true
