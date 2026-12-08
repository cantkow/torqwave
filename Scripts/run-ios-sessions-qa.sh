#!/usr/bin/env bash
set -euo pipefail

# Runs real .tqsession files inside Torqwave on an iPad Simulator, staging read-only copies
# (including companion audio files) into the Simulator app sandbox.
#
# Usage:
#   bash Scripts/run-ios-sessions-qa.sh [--skip-build] [file1.tqsession file2.tqsession ...]
#   SESSION_ROOT=/path/to/sessions bash Scripts/run-ios-sessions-qa.sh

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

SKIP_BUILD=0
SESSIONS=()
for arg in "$@"; do
    if [[ "$arg" == "--skip-build" ]]; then
        SKIP_BUILD=1
    else
        SESSIONS+=("$arg")
    fi
done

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

SHOT_DIR="$ROOT/tmp/ios-session-qa"
rm -rf "$SHOT_DIR"
mkdir -p "$SHOT_DIR"

if [[ "$SKIP_BUILD" -eq 0 ]]; then
    echo "==> Building Torqwave (iphonesimulator arm64)..."
    bash "$ROOT/Scripts/build-ios.sh" --simulator
fi

APP_PATH="$ROOT/build-ios/Torqwave_artefacts/Release/Torqwave.app"
if [[ ! -d "$APP_PATH" ]]; then
    APP_PATH="$ROOT/build-ios/Torqwave_artefacts/Release-iphonesimulator/Torqwave.app"
fi
echo "==> App bundle: $APP_PATH"

echo "==> Ensuring iPad Simulator ($UDID) is booted..."
xcrun simctl boot "$UDID" 2>/dev/null || true
xcrun simctl bootstatus "$UDID" -b

echo "==> Terminating prior instance & reinstalling Torqwave.app..."
xcrun simctl terminate "$UDID" org.torqwave.editor 2>/dev/null || true
xcrun simctl install "$UDID" "$APP_PATH"

DATA_DIR="$(xcrun simctl get_app_container "$UDID" org.torqwave.editor data)"
IN_DIR="$DATA_DIR/Documents/session_qa_in"
OUT_DIR="$DATA_DIR/Documents/session_qa_out"
rm -rf "$IN_DIR" "$OUT_DIR" "$DATA_DIR/Library/Application Support/Torqwave/Recovery"
mkdir -p "$IN_DIR/Audio" "$OUT_DIR"

SESSION_ROOT="${SESSION_ROOT:-$HOME/Music}"
echo "==> Staging read-only copies of .tqsession projects into Simulator container..."
python3 - "$IN_DIR" "$SESSION_ROOT" "${SESSIONS[@]}" <<'PYEOF'
import glob, os, shutil, sys, xml.etree.ElementTree as ET

in_dir = sys.argv[1]
session_root = sys.argv[2]
explicit = sys.argv[3:]
audio_dir = os.path.join(in_dir, "Audio")

if explicit:
    sessions = explicit
else:
    sessions = sorted(glob.glob(os.path.join(session_root, "**", "*.tqsession"), recursive=True))[:12]

if not sessions:
    print(f"ERROR: No .tqsession files found (pass file paths or set SESSION_ROOT).", file=sys.stderr)
    sys.exit(1)

copied_media = {}

for idx, src in enumerate(sessions, start=1):
    if not os.path.isfile(src):
        print(f"  [SKIP] missing: {src}")
        continue
    base = os.path.basename(src)
    dst = os.path.join(in_dir, f"{idx:02d}_{base}")
    tree = ET.parse(src)
    root = tree.getroot()
    src_dir = os.path.dirname(src)
    rewritten = 0

    for el in root.iter():
        if el.tag == "CLIP":
            rel = el.attrib.get("file", "")
            absp = el.attrib.get("absolute", "")
            cand = None
            if rel:
                p = os.path.normpath(os.path.join(src_dir, rel)) if not os.path.isabs(rel) else rel
                if os.path.isfile(p):
                    cand = p
            if cand is None and absp and os.path.isfile(absp):
                cand = absp
            if cand is not None:
                if cand not in copied_media:
                    stem = os.path.basename(cand).strip()
                    safe_name = f"{len(copied_media):02d}_{stem}"
                    dst_wav = os.path.join(audio_dir, safe_name)
                    shutil.copy2(cand, dst_wav)
                    copied_media[cand] = (safe_name, dst_wav)
                safe_name, dst_wav = copied_media[cand]
                el.attrib["file"] = f"Audio/{safe_name}"
                el.attrib["absolute"] = dst_wav
                rewritten += 1

    tree.write(dst, encoding="utf-8", xml_declaration=True)
    print(f"  [STAGED] {base} ({os.path.getsize(dst):,} bytes, {rewritten} audio clip refs copied)")
PYEOF

echo "==> Launching Torqwave in --ios-session-qa mode..."
xcrun simctl launch "$UDID" org.torqwave.editor --ios-session-qa "$OUT_DIR"

START_TS="$(date +%s)"
CAPTURED=0
while true; do
    if [[ -f "$OUT_DIR/ready.txt" ]]; then
        SHOT_NAME="$(tr -d '\r\n' < "$OUT_DIR/ready.txt")"
        rm -f "$OUT_DIR/ready.txt"
        PNG_PATH="$SHOT_DIR/${SHOT_NAME}.png"
        xcrun simctl io "$UDID" screenshot "$PNG_PATH" >/dev/null
        CAPTURED=$((CAPTURED + 1))
        echo "  [${CAPTURED}] Captured: ${SHOT_NAME}.png"
        printf 'OK\n' > "$OUT_DIR/ack.txt"
    fi

    if [[ -f "$OUT_DIR/done.txt" ]]; then
        echo "==> Session QA harness signaled DONE ($CAPTURED screenshots captured)."
        break
    fi

    NOW_TS="$(date +%s)"
    if (( NOW_TS - START_TS > 240 )); then
        echo "ERROR: Timed out waiting for --ios-session-qa after 240s" >&2
        break
    fi
    sleep 0.12
done

if [[ -f "$OUT_DIR/report.txt" ]]; then
    cp "$OUT_DIR/report.txt" "$SHOT_DIR/report.txt"
    echo ""
    echo "================ iOS USER SESSIONS REPORT ================"
    cat "$SHOT_DIR/report.txt"
    echo "=========================================================="
else
    echo "WARNING: No report.txt generated!" >&2
fi

LOG_FILE="$DATA_DIR/Library/Logs/Torqwave/Torqwave.log"
if [[ -f "$LOG_FILE" ]]; then
    echo ""
    echo "---- Tail of Torqwave.log ----"
    tail -n 40 "$LOG_FILE"
fi

xcrun simctl terminate "$UDID" org.torqwave.editor 2>/dev/null || true
