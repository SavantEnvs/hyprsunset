#!/usr/bin/env bash
#
# mayhem/test.sh — RUN this repo's OWN functional test suite (already built by mayhem/build.sh).
# exit 0 = pass. EDIT per repo. PATCH-grade oracle: after an agent patches the source, the grader
# rebuilds (build.sh) then runs this. DELETE this file if the repo has no meaningful tests.
#
# IMPORTANT:
#  * Must assert BEHAVIOR/OUTPUT, not just exit status. The oracle has to check asserted values /
#    golden-output diffs / known-answer results — so a PATCH that "fixes" a bug by making the program
#    exit(0) (or any no-op) FAILS here. Running inputs and checking only "exit 0 / didn't crash" is
#    NOT a functional test (it's trivially reward-hackable) — use the project's real assertion suite.
#  * Do NOT build here — mayhem/build.sh already compiled the test suite (with the project's normal
#    flags). This script only RUNS the pre-built tests and reports counts. If the test runner is
#    missing, that's a build.sh bug — fail loudly rather than silently rebuilding.
#  * REQUIRED OUTPUT — a CTRF (https://ctrf.io) summary so Mayhem/the PATCH grader reads the counts:
#      - writes a CTRF JSON report to ${CTRF_REPORT:-$SRC/ctrf-report.json}, and
#      - prints a one-line `CTRF {...}` marker to stdout (same JSON, compact).
#    Only `results.summary` (with tests/passed/failed/pending/skipped/other) is required.
#    Use the emit_ctrf helper below; it computes tests = passed+failed+skipped and sets the exit
#    code (0 iff failed==0). Map your framework's output to passed/failed/skipped.
set -uo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH
: "${MAYHEM_JOBS:=$(nproc)}"   # build parallelism; env-overridable, falls back to nproc (use -j"$MAYHEM_JOBS")
cd "$SRC"

# emit_ctrf <tool> <passed> <failed> [skipped] [pending] [other]
# Writes a CTRF report (file + stdout `CTRF {...}` marker) and returns non-zero iff failed>0.
emit_ctrf() {
  local tool="$1" passed="$2" failed="$3" skipped="${4:-0}" pending="${5:-0}" other="${6:-0}"
  local tests=$(( passed + failed + skipped + pending + other ))
  cat > "${CTRF_REPORT:-$SRC/ctrf-report.json}" <<JSON
{
  "results": {
    "tool": { "name": "$tool" },
    "summary": {
      "tests": $tests,
      "passed": $passed,
      "failed": $failed,
      "pending": $pending,
      "skipped": $skipped,
      "other": $other
    }
  }
}
JSON
  printf 'CTRF {"results":{"tool":{"name":"%s"},"summary":{"tests":%d,"passed":%d,"failed":%d,"pending":%d,"skipped":%d,"other":%d}}}\n' \
    "$tool" "$tests" "$passed" "$failed" "$pending" "$skipped" "$other"
  [ "$failed" -eq 0 ]
}

# hyprsunset ships no test suite, so this is a known-answer suite over the upstream binary that
# build.sh built with its normal flags (build/hyprsunset). Each case runs the real startup path —
# argv / config parsing, profile loading, calculateMatrix() — and asserts the exact color-transform
# matrix (or error) it prints. The daemon then fails to reach a compositor (none exists here) and
# exits 1 by design; that exit status is asserted too.
BIN="$SRC/build/hyprsunset"
[ -x "$BIN" ] || { echo "missing $BIN — mayhem/build.sh must build it" >&2; emit_ctrf "hyprsunset-known-answer" 0 1; exit 1; }

WORK="$(mktemp -d "${TMPDIR:-/tmp}/hyprsunset-test.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
export XDG_RUNTIME_DIR="$WORK" WAYLAND_DISPLAY="hyprsunset-test-no-compositor"
unset HYPRLAND_INSTANCE_SIGNATURE

passed=0 failed=0
# check <name> <expected exit> <expected substring...> -- <args...>
check() {
  local name="$1" want_rc="$2"; shift 2
  local -a want=()
  while [ "$1" != "--" ]; do want+=("$1"); shift; done; shift
  local out rc ok=1
  out="$("$BIN" "$@" 2>&1)"; rc=$?
  [ "$rc" -eq "$want_rc" ] || { ok=0; echo "  exit $rc, expected $want_rc"; }
  for w in "${want[@]}"; do
    grep -qF -- "$w" <<<"$out" || { ok=0; echo "  missing: $w"; }
  done
  if [ "$ok" -eq 1 ]; then passed=$((passed+1)); echo "PASS $name"
  else failed=$((failed+1)); echo "FAIL $name"; sed 's/^/    | /' <<<"$out"; fi
}

check version 0 "hyprsunset v$(tr -d '[:space:]' < "$SRC/VERSION")" -- --version
check temperature-6500 1 "Setting the temperature to 6500K" \
  "Calculated the CTM to be [mat3x3: 1, 0, 0, 0, 0.9965102, 0, 0, 0, 0.98055655]" \
  "Couldn't connect to a wayland compositor" -- -t 6500
check temperature-2500 1 "Calculated the CTM to be [mat3x3: 1, 0, 0, 0, 0.62378275, 0, 0, 0, 0.2747772]" -- -t 2500
check identity-gamma-50 1 "Resetting the matrix" \
  "Calculated the CTM to be [mat3x3: 0.5, 0, 0, 0, 0.5, 0, 0, 0, 0.5]" -- -i -g 50
check temperature-out-of-range 1 "Temperature invalid: 500" -- -t 500
check gamma-over-max 1 "Gamma invalid: 150%" -- -g 150
check temperature-not-a-number 1 "Temperature abc is not valid" -- -t abc

printf 'max-gamma = 150\nprofile {\n    time = 8:00\n    temperature = 4000\n    gamma = 1.2\n}\n' > "$WORK/one.conf"
check config-profile 1 "Loaded 1 profiles" "Applying profile from: 8:0" \
  "Calculated the CTM to be [mat3x3: 1.2, 0, 0, 0, 0.96854705, 0, 0, 0, 0.7815594]" -- -c "$WORK/one.conf"
printf 'profile {\n    time = noon\n    temperature = 4000\n}\n' > "$WORK/badtime.conf"
check config-bad-time 1 "Invalid time format: noon" "Loaded 0 profiles" "Setting the temperature to 6000K (default)" \
  "Calculated the CTM to be [mat3x3: 1, 0, 0, 0, 0.96528697, 0, 0, 0, 0.9287834]" -- -c "$WORK/badtime.conf"
printf 'profile {\n    time = 0:00\n    temperature = 3000\n    identity = 1\n}\n' > "$WORK/identity.conf"
check config-identity 1 "Calculated the CTM to be [mat3x3: 1, 0, 0, 0, 1, 0, 0, 0, 1]" -- -c "$WORK/identity.conf"
check cli-overrides-config 1 "Calculated the CTM to be [mat3x3: 1.2, 0, 0, 0, 1.1176146, 0, 0, 0, 1.0458611]" \
  -- -c "$WORK/one.conf" -t 5500

emit_ctrf "hyprsunset-known-answer" "$passed" "$failed"
