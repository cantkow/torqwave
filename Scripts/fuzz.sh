#!/usr/bin/env bash
set -euo pipefail

# Torqwave & TorqCore Fuzzing Harness Runner
# Builds and runs ASan + UBSan fuzz targets (auto-selecting LLVM libFuzzer when available,
# or falling back cleanly to the built-in standalone mutator on Apple Xcode Clang).
#
# Examples:
#   bash Scripts/fuzz.sh                                 # build + fuzz all 6 targets (20s each)
#   bash Scripts/fuzz.sh --time 120 fuzz_audio_codecs    # fuzz audio codecs for 2 minutes
#   bash Scripts/fuzz.sh --runs 50000 fuzz_truetype      # fixed iteration count
#   bash Scripts/fuzz.sh --repro fuzz_ni_importers build-fuzz/crashes/crash-xxx
#   bash Scripts/fuzz.sh --list                          # list available targets

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="${ROOT}/build-fuzz"
CORPUS_DIR="${BUILD_DIR}/corpus"
CRASH_DIR="${BUILD_DIR}/crashes"

ALL_TARGETS=(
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

TIME_SEC=20
RUNS=""
JOBS=""
ENGINE="auto"
BUILD_ONLY=0
CLEAN=0
REPRO_TARGET=""
REPRO_FILE=""
SELECTED=()

usage() {
    cat <<EOF
Usage: bash Scripts/fuzz.sh [options] [target ...]

Options:
  --time <sec>           Seconds to fuzz each target (default: ${TIME_SEC})
  --runs <n>             Exact number of iterations per target (overrides --time)
  --jobs <n>             Parallel build jobs (default: CPU count)
  --engine <mode>        auto | libfuzzer | standalone (default: auto)
  --build-only           Configure and build fuzzers without running them
  --repro <target> <f>   Replay a crashing input file against <target>
  --list                 List available fuzz targets
  --clean                Remove build-fuzz/ before configuring
  -h, --help             Show this help

Targets:
  ${ALL_TARGETS[*]}
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --time)       TIME_SEC="$2"; shift 2 ;;
        --runs)       RUNS="$2"; shift 2 ;;
        --jobs)       JOBS="$2"; shift 2 ;;
        --engine)     ENGINE="$2"; shift 2 ;;
        --build-only) BUILD_ONLY=1; shift ;;
        --clean)      CLEAN=1; shift ;;
        --repro)      REPRO_TARGET="$2"; REPRO_FILE="$3"; shift 3 ;;
        --list)       printf '%s\n' "${ALL_TARGETS[@]}"; exit 0 ;;
        -h|--help)    usage; exit 0 ;;
        -*)           echo "Unknown option: $1" >&2; usage; exit 1 ;;
        *)            SELECTED+=("$1"); shift ;;
    esac
done

if [[ -z "${JOBS}" ]]; then
    if command -v nproc >/dev/null 2>&1; then
        JOBS="$(nproc)"
    else
        JOBS="$(sysctl -n hw.ncpu 2>/dev/null || echo 8)"
    fi
fi

if [[ ${CLEAN} -eq 1 ]]; then
    rm -rf "${BUILD_DIR}"
fi

# Auto-detect LLVM clang++ with libFuzzer support if available.
CC_BIN="${CC:-}"
CXX_BIN="${CXX:-}"
if [[ "${ENGINE}" != "standalone" && -z "${CXX_BIN}" ]]; then
    for cand in /opt/homebrew/opt/llvm/bin/clang++ /usr/local/opt/llvm/bin/clang++ "$(command -v clang++ 2>/dev/null || true)"; do
        if [[ -n "${cand}" && -x "${cand}" ]]; then
            tmp_c="$(mktemp /tmp/tq_fz_probe.XXXXXX.cpp)"
            tmp_o="${tmp_c%.cpp}.out"
            echo 'extern "C" int LLVMFuzzerTestOneInput(const unsigned char*, unsigned long){return 0;}' > "${tmp_c}"
            if "${cand}" -fsanitize=fuzzer,address,undefined "${tmp_c}" -o "${tmp_o}" >/dev/null 2>&1; then
                CXX_BIN="${cand}"
                CC_BIN="${cand%++}"
                ENGINE="libfuzzer"
                rm -f "${tmp_c}" "${tmp_o}"
                break
            fi
            rm -f "${tmp_c}" "${tmp_o}"
        fi
    done
fi

if [[ "${ENGINE}" == "auto" ]]; then
    ENGINE="standalone"
fi

echo "== Torqwave Fuzzing Harness (engine: ${ENGINE}, jobs: ${JOBS})"

CMAKE_ARGS=(
    -S "${ROOT}"
    -B "${BUILD_DIR}"
    -DCMAKE_BUILD_TYPE=RelWithDebInfo
    -DTORQWAVE_BUILD_FUZZERS=ON
    -DTORQWAVE_FUZZ_ENGINE="${ENGINE}"
)
if command -v ninja >/dev/null 2>&1; then
    CMAKE_ARGS+=(-G Ninja)
fi
if [[ -n "${CC_BIN}" ]]; then
    CMAKE_ARGS+=(-DCMAKE_C_COMPILER="${CC_BIN}")
fi
if [[ -n "${CXX_BIN}" ]]; then
    CMAKE_ARGS+=(-DCMAKE_CXX_COMPILER="${CXX_BIN}")
fi

cmake "${CMAKE_ARGS[@]}"

if [[ -n "${REPRO_TARGET}" ]]; then
    BUILD_TARGETS=("${REPRO_TARGET}")
elif [[ ${#SELECTED[@]} -gt 0 ]]; then
    BUILD_TARGETS=(torqwave_fuzz_seeds "${SELECTED[@]}")
else
    BUILD_TARGETS=(torqwave_fuzz_seeds "${ALL_TARGETS[@]}")
fi

cmake --build "${BUILD_DIR}" --target "${BUILD_TARGETS[@]}" -j "${JOBS}"

if [[ ${BUILD_ONLY} -eq 1 ]]; then
    echo "== Build complete: ${BUILD_DIR}/fuzz_bin"
    exit 0
fi

export ASAN_OPTIONS="detect_leaks=0:abort_on_error=1:symbolize=1"
export UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1:abort_on_error=1"

if [[ -n "${REPRO_TARGET}" ]]; then
    echo "== Replaying ${REPRO_FILE} on ${REPRO_TARGET}"
    "${BUILD_DIR}/fuzz_bin/${REPRO_TARGET}" "${REPRO_FILE}"
    exit 0
fi

mkdir -p "${CORPUS_DIR}" "${CRASH_DIR}"
"${BUILD_DIR}/fuzz_bin/torqwave_fuzz_seeds" "${CORPUS_DIR}"

if [[ ${#SELECTED[@]} -gt 0 ]]; then
    RUN_TARGETS=("${SELECTED[@]}")
else
    RUN_TARGETS=("${ALL_TARGETS[@]}")
fi

FAILED=()
for tgt in "${RUN_TARGETS[@]}"; do
    bin="${BUILD_DIR}/fuzz_bin/${tgt}"
    t_corpus="${CORPUS_DIR}/${tgt}"
    mkdir -p "${t_corpus}"

    echo ""
    echo "================================================================"
    echo "== Fuzzing ${tgt} (${ENGINE})"
    echo "================================================================"

    args=(
        "${t_corpus}"
        "-artifact_prefix=${CRASH_DIR}/${tgt}-"
        "-max_len=65536"
    )
    if [[ -n "${RUNS}" ]]; then
        args+=("-runs=${RUNS}")
    else
        args+=("-max_total_time=${TIME_SEC}")
    fi

    if ! "${bin}" "${args[@]}"; then
        echo "!! CRASH / SANITIZER HIT in ${tgt} (check ${CRASH_DIR}/${tgt}-*)" >&2
        FAILED+=("${tgt}")
    fi
done

echo ""
if [[ ${#FAILED[@]} -gt 0 ]]; then
    echo "== Fuzzing finished with failures in: ${FAILED[*]}" >&2
    echo "   Artifacts saved under: ${CRASH_DIR}" >&2
    exit 1
fi

echo "== All ${#RUN_TARGETS[@]} fuzz targets passed cleanly with zero ASan/UBSan findings!"
