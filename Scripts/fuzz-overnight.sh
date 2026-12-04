#!/usr/bin/env bash
set -euo pipefail

# Autonomous Overnight Parallel Fuzzing Supervisor for Torqwave & TorqCore.
# Runs all 6 coverage-guided ASan+UBSan fuzz targets in parallel under caffeinate -i,
# auto-restarting any target that hits a crash/hang (saving every unique artifact + stack trace)
# and writing a live morning report to build-fuzz/overnight-<timestamp>/SUMMARY.md.
#
# Usage:
#   bash Scripts/fuzz-overnight.sh                # 8 hours (default) across all 6 targets
#   bash Scripts/fuzz-overnight.sh --hours 4      # 4 hours
#   bash Scripts/fuzz-overnight.sh --minutes 30   # 30 minutes

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="${ROOT}/build-fuzz"
CORPUS_DIR="${BUILD_DIR}/corpus"

DURATION_SEC=$((8 * 3600))
MAX_CRASHES_PER_TARGET=30
JOBS=""

while [[ $# -gt 0 ]]; do
    case "$1" in
        --hours)       DURATION_SEC=$(( $2 * 3600 )); shift 2 ;;
        --minutes)     DURATION_SEC=$(( $2 * 60 )); shift 2 ;;
        --seconds)     DURATION_SEC="$2"; shift 2 ;;
        --forever)     DURATION_SEC=0; shift ;;
        --max-crashes) MAX_CRASHES_PER_TARGET="$2"; shift 2 ;;
        --jobs)        JOBS="$2"; shift 2 ;;
        -h|--help)
            echo "Usage: bash Scripts/fuzz-overnight.sh [--hours N | --minutes N | --seconds N | --forever] [--max-crashes N]"
            exit 0 ;;
        *) echo "Unknown arg: $1" >&2; exit 1 ;;
    esac
done

if [[ -z "${JOBS}" ]]; then
    JOBS="$(sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 8)"
fi

TARGETS=(
    fuzz_audio_codecs
    fuzz_data_formats
    fuzz_truetype
    fuzz_ni_importers
    fuzz_sampler_importers
    fuzz_markers_csv
    fuzz_adm_bwf
    fuzz_flp_import
    fuzz_dawproject
    fuzz_session_patterns
)

# 1. Build all coverage-guided fuzzers + generate fresh seeds.
bash "${ROOT}/Scripts/fuzz.sh" --build-only --jobs "${JOBS}"
mkdir -p "${CORPUS_DIR}"
"${BUILD_DIR}/fuzz_bin/torqwave_fuzz_seeds" "${CORPUS_DIR}"

STAMP="$(date +%Y%m%d-%H%M%S)"
OUT_DIR="${BUILD_DIR}/overnight-${STAMP}"
CRASH_DIR="${OUT_DIR}/crashes"
LOG_DIR="${OUT_DIR}/logs"
SUMMARY="${OUT_DIR}/SUMMARY.md"
mkdir -p "${CRASH_DIR}" "${LOG_DIR}"
ln -sfn "${OUT_DIR}" "${BUILD_DIR}/overnight-latest"

export ASAN_OPTIONS="detect_leaks=0:abort_on_error=1:symbolize=1"
export UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1:abort_on_error=1"

START_EPOCH="$(date +%s)"
if [[ ${DURATION_SEC} -gt 0 ]]; then
    END_EPOCH=$((START_EPOCH + DURATION_SEC))
    BUDGET_LABEL="$((DURATION_SEC / 60)) min"
else
    END_EPOCH=0
    BUDGET_LABEL="continuous (until stopped)"
fi

write_summary() {
    local status="$1"
    local now_epoch elapsed_min
    now_epoch="$(date +%s)"
    elapsed_min=$(( (now_epoch - START_EPOCH) / 60 ))
    {
        echo "# Torqwave Overnight Fuzzing Report (${STAMP})"
        echo ""
        echo "- **Status:** ${status}"
        echo "- **Host:** $(uname -s) $(uname -m)"
        echo "- **Started:** $(date -r "${START_EPOCH}" '+%Y-%m-%d %H:%M:%S' 2>/dev/null || date '+%Y-%m-%d %H:%M:%S')"
        echo "- **Elapsed:** ${elapsed_min} min (budget: ${BUDGET_LABEL})"
        echo "- **Artifacts:** \`${OUT_DIR}\`"
        echo ""
        echo "## Target Summary"
        echo ""
        echo "| Target | Runs | Crashes/Hangs | Corpus Files | Latest Progress |"
        echo "|---|---:|---:|---:|---|"
        for tgt in "${TARGETS[@]}"; do
            local runs crashes corp_n latest
            runs="$(ls "${LOG_DIR}/${tgt}-run"*.log 2>/dev/null | wc -l | tr -d ' ')"
            crashes="$(ls "${CRASH_DIR}/${tgt}-"* 2>/dev/null | wc -l | tr -d ' ')"
            corp_n="$(ls "${CORPUS_DIR}/${tgt}/"* 2>/dev/null | wc -l | tr -d ' ')"
            latest="$(grep -E '^\[cov-fuzz\] (t=|Done:|Start:)' "${LOG_DIR}/${tgt}-run"*.log 2>/dev/null | tail -n 1 | sed 's/.*\[cov-fuzz\] //' || true)"
            [[ -z "${latest}" ]] && latest="running..."
            echo "| \`${tgt}\` | ${runs} | ${crashes} | ${corp_n} | ${latest} |"
        done
        echo ""
        echo "## Unique Sanitizer / Crash Signatures"
        echo ""
        local sigs
        sigs="$(grep -hE 'SUMMARY: |ERROR: AddressSanitizer:|runtime error:|Saved failing input' "${LOG_DIR}"/*.log 2>/dev/null | sort | uniq -c | sort -rn || true)"
        if [[ -n "${sigs}" ]]; then
            echo '```text'
            echo "${sigs}"
            echo '```'
        else
            echo "Zero crashes or sanitizer hits so far."
        fi
        echo ""
        echo "## Reproducing Any Finding"
        echo ""
        echo '```bash'
        echo "bash Scripts/fuzz.sh --repro <target> ${CRASH_DIR}/<artifact-file>"
        echo '```'
    } > "${SUMMARY}.tmp" && mv "${SUMMARY}.tmp" "${SUMMARY}"
}

run_worker() {
    local tgt="$1"
    local bin="${BUILD_DIR}/fuzz_bin/${tgt}"
    local t_corpus="${CORPUS_DIR}/${tgt}"
    local run=0
    local crashes=0

    while true; do
        local now rem
        now="$(date +%s)"
        if [[ ${END_EPOCH} -gt 0 ]]; then
            rem=$((END_EPOCH - now))
            if [[ ${rem} -le 0 ]]; then
                break
            fi
        else
            # Continuous mode: run in 24-hour slices and loop until stopped
            rem=86400
        fi
        if [[ ${crashes} -ge ${MAX_CRASHES_PER_TARGET} ]]; then
            echo "[${tgt}] Reached crash cap (${MAX_CRASHES_PER_TARGET}); stopping worker to preserve disk." >> "${LOG_DIR}/${tgt}-supervisor.log"
            break
        fi

        run=$((run + 1))
        local run_seed=$(( (now * 1000003 + run * 9176 + $$) & 0x7fffffff ))
        local run_log="${LOG_DIR}/${tgt}-run${run}.log"
        local prefix="${CRASH_DIR}/${tgt}-run${run}-"

        set +e
        "${bin}" "${t_corpus}" \
            "-max_total_time=${rem}" \
            "-seed=${run_seed}" \
            "-max_len=65536" \
            "-timeout=5" \
            "-artifact_prefix=${prefix}" \
            > "${run_log}" 2>&1
        local rc=$?
        set -e

        if [[ ${rc} -ne 0 ]]; then
            crashes=$((crashes + 1))
            local summary_line
            summary_line="$(grep -m1 -E 'SUMMARY:|ERROR:|runtime error:|Saved failing input' "${run_log}" || echo "exit code ${rc}")"
            echo "[$(date '+%H:%M:%S')] [${tgt}] CRASH #${crashes} (run ${run}, rc=${rc}): ${summary_line}" >> "${LOG_DIR}/${tgt}-supervisor.log"
            sleep 1
        elif [[ ${END_EPOCH} -gt 0 ]]; then
            # Normal time-budget completion
            break
        fi
    done
}

WORKER_PIDS=()
cleanup() {
    for pid in "${WORKER_PIDS[@]:-}"; do
        kill "${pid}" 2>/dev/null || true
    done
    write_summary "STOPPED"
}
trap cleanup INT TERM

write_summary "RUNNING"
echo "== Starting Torqwave Overnight Fuzzing (${#TARGETS[@]} parallel coverage-guided targets, budget=${BUDGET_LABEL})"
echo "== Live report: ${SUMMARY}"
echo "== Symlink:     ${BUILD_DIR}/overnight-latest/SUMMARY.md"

for tgt in "${TARGETS[@]}"; do
    run_worker "${tgt}" &
    WORKER_PIDS+=($!)
done

# Periodic summary updater while workers are active
while true; do
    alive=0
    for pid in "${WORKER_PIDS[@]}"; do
        if kill -0 "${pid}" 2>/dev/null; then
            alive=$((alive + 1))
        fi
    done
    if [[ ${alive} -eq 0 ]]; then
        break
    fi
    write_summary "RUNNING (${alive}/${#TARGETS[@]} workers active)"
    sleep 30
done

wait || true
write_summary "COMPLETED"
echo "== Overnight fuzzing completed! Report: ${SUMMARY}"
cat "${SUMMARY}"
