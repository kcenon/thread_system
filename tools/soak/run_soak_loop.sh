#!/usr/bin/env bash
# Continuous soak driver for thread_system (Tier A CI diagnostic & Tier B 24h Docker soak).
# Cycles stress_tests in CI-shortened iterations until SIGTERM/SIGINT.
set -euo pipefail
trap '' PIPE

BUILD_DIR="${1:-build-soak}"
STRESS_BIN=""
for candidate in "${BUILD_DIR}/bin/stress_tests" "${BUILD_DIR}/tests/integration_tests/stress/stress_tests"; do
  if [[ -x "${candidate}" ]]; then
    STRESS_BIN="${candidate}"
    break
  fi
done

if [[ -z "${STRESS_BIN}" ]]; then
  echo "Error: stress_tests binary not found in ${BUILD_DIR}" >&2
  exit 2
fi

export CI=true

STOP=0
CHILD_PID=""
handle_stop() {
  STOP=1
  if [[ -n "${CHILD_PID}" ]]; then
    kill -TERM "${CHILD_PID}" 2>/dev/null || true
  fi
}
trap handle_stop TERM INT

run_step() {
  "$@" > /dev/null &
  CHILD_PID=$!
  local rc=0
  wait "${CHILD_PID}" || rc=$?
  CHILD_PID=""
  if [[ "${STOP}" -ne 0 ]]; then
    return 0
  fi
  return "${rc}"
}

ITER=0
while [[ "${STOP}" -eq 0 ]]; do
  ITER=$((ITER + 1))
  run_step "${STRESS_BIN}" --gtest_filter='-*.LongRunning*'
  if (( ITER % 5 == 0 )); then
    echo "[soak] completed ${ITER} iterations"
  fi
done

echo "[soak] clean shutdown after ${ITER} iterations"
exit 0
