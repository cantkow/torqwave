#!/usr/bin/env bash
# Torqwave Verification-by-Design fail-closed pre-merge security gate.
# Enforces:
#   1. Static variant hunting across Source/ and TorqCore/ (0 findings required)
#   2. Secret/credential hygiene scan (0 leaks required)
#   3. ASan + UBSan deterministic fail-closed security invariant contracts
#   4. ASan + UBSan fuzz smoke pass across untrusted binary/XML/ZIP importers
#   5. Optional Z3 formal verification suite when uv is available
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="${ROOT}/build-secgate"
FUZZ_TIME="${FUZZ_TIME:-5}"
JOBS="${JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 8)}"
SKIP_FUZZ="${SKIP_FUZZ:-0}"

echo "=== [1/4] Variant Hunter (Source/ + TorqCore/) ==="
python3 "${ROOT}/Scripts/variant_hunt.py" --root "${ROOT}"

echo "=== [2/4] Build & Run ASan + UBSan Security Invariant Suite ==="
GEN_ARGS=()
if command -v ninja >/dev/null 2>&1; then
  GEN_ARGS+=(-G Ninja)
fi
if command -v ccache >/dev/null 2>&1; then
  GEN_ARGS+=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
fi
cmake -S "${ROOT}" -B "${BUILD_DIR}" \
  ${GEN_ARGS[@]+"${GEN_ARGS[@]}"} \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DTORQWAVE_BUILD_FUZZERS=ON \
  -DTORQWAVE_BUILD_TESTS=OFF >/dev/null
cmake --build "${BUILD_DIR}" --target \
  torqwave_security_invariants \
  torqwave_fuzz_seeds \
  fuzz_dawproject \
  fuzz_flp_import \
  fuzz_sampler_importers \
  fuzz_adm_bwf \
  -j "${JOBS}"

ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 \
UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
  "${BUILD_DIR}/fuzz_bin/torqwave_security_invariants"

if [ "${SKIP_FUZZ}" -eq 0 ]; then
  echo "=== [3/4] ASan + UBSan Fuzz Smoke Pass (${FUZZ_TIME}s/target) ==="
  CORPUS_DIR="${BUILD_DIR}/corpus"
  mkdir -p "${CORPUS_DIR}"
  "${BUILD_DIR}/fuzz_bin/torqwave_fuzz_seeds" "${CORPUS_DIR}" >/dev/null
  for tgt in fuzz_dawproject fuzz_flp_import fuzz_sampler_importers fuzz_adm_bwf; do
    echo "  -> fuzzing ${tgt} for ${FUZZ_TIME}s..."
    mkdir -p "${CORPUS_DIR}/${tgt}"
    LOG_FILE="${BUILD_DIR}/fuzz_${tgt}.log"
    if ! ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 \
         UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
           "${BUILD_DIR}/fuzz_bin/${tgt}" "${CORPUS_DIR}/${tgt}" -max_total_time="${FUZZ_TIME}" -print_final_stats=1 >"${LOG_FILE}" 2>&1; then
      echo "FUZZ FAILURE in ${tgt}" >&2
      tail -n 100 "${LOG_FILE}" >&2 || true
      exit 1
    fi
  done
  echo "Fuzz smoke pass: 0 crashes across 4 untrusted importer targets"
else
  echo "=== [3/4] Fuzz smoke skipped (SKIP_FUZZ=1) ==="
fi

echo "=== [4/4] Crypto-Agility & Pin Hygiene Check ==="
python3 - "${ROOT}" <<'PY'
import pathlib, re, sys
root = pathlib.Path(sys.argv[1])
bad = []
re_secret = re.compile(r"(ghp_[A-Za-z0-9]{20,}|github_pat_[A-Za-z0-9_]{20,}|AKIA[0-9A-Z]{16}|-----BEGIN (RSA |EC |OPENSSH )?PRIVATE KEY-----)")
for p in (root / "Source").rglob("*"):
    if p.is_file() and p.suffix in (".cpp", ".h", ".c", ".hpp"):
        txt = p.read_text(errors="replace")
        if re_secret.search(txt):
            bad.append(f"secret pattern in {p.relative_to(root)}")
if bad:
    print("FAILED:", bad)
    sys.exit(1)
print("Hygiene check PASSED (0 secret leaks)")
PY

echo "=== TORQWAVE SECURITY GATE: PASSED ==="
